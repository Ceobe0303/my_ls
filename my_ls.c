#define _GNU_SOURCE         // 启用 GNU 扩展，同时也启用 POSIX 接口

#include<stdio.h>
#include<stdlib.h>
#include<stdbool.h>
#include<stdint.h>
#include<string.h>
#include<unistd.h>
#include<dirent.h>
#include<errno.h>
#include<sys/stat.h>    
#include<pwd.h>         // TLPI 第8.4节
#include<grp.h>
#include<time.h>

// 已实现 -a -t -r -i -s -l -R

// 判断调用的函数
typedef struct {
    bool all, long_form, recursive, time_sort, reverse, inode, blocks, human;
    bool color;
} Options;

// 一个目录项显示的名称
typedef struct {
    char *name;
    struct stat st;
    char *full_path;
} Entry;

// 保存当前目录的列宽
typedef struct {
    int inode, blocks, links, owner, group, size;
} ColumnWidths;

// 记录递归路径上的目录的设备号
typedef struct DirectoryAncestor {
    dev_t device;       // 目录所在设备
    ino_t inode;        // 目录在设备上的 inode 编号
    const struct DirectoryAncestor *parent;     // 指向上一层的记录
} DirectoryAncestor;

// 换算磁盘占用量，向上取整
static uintmax_t blocks_to_kib(uintmax_t blocks){
    return blocks / 2 + blocks % 2;
}

// 记录列宽
static void update_width(int *width, int current){
    if(current > *width) *width = current;
}

// 遍历当前目录的条目，算出每个启用字段需要多宽，对齐不同文件
static ColumnWidths meansure_columns(const Entry *entries, size_t count, const Options *options){
    ColumnWidths widths = {0};
    for(size_t i = 0; i < count; i++){
        const struct stat *st = &entries[i].st;
        if(options->inode){     // -i
            update_width(&widths.inode, snprintf(NULL, 0, "%ju", (uintmax_t)st->st_ino));
        }
        if(options->blocks){    // -s
            update_width(&widths.blocks, snprintf(NULL, 0, "%ju", blocks_to_kib((uintmax_t)st->st_blocks)));
        }
        if(options->long_form){ // -l
            update_width(&widths.links, snprintf(NULL, 0, "%ju", (uintmax_t)st->st_nlink));
            update_width(&widths.size, snprintf(NULL, 0, "%jd", (intmax_t)st->st_size));        // st->st_size 的类型是 off_t，为有符号整型

            // 所有者
            const struct passwd *owner = getpwuid(st->st_uid);
            update_width(&widths.owner, owner ? snprintf(NULL, 0, "%s", owner->pw_name) : snprintf(NULL, 0, "%ju", (uintmax_t)st->st_uid));
            // 所属组
            const struct group *group = getgrgid(st->st_gid);
            update_width(&widths.group, group ? snprintf(NULL, 0, "%s", group->gr_name) : snprintf(NULL, 0, "%ju", (uintmax_t)st->st_gid));
        }
    }
    return widths;
}

// 名字排序
static int compare_name(const void *left, const void *right){
    const Entry *a = left;
    const Entry *b = right;
    return strcmp(a->name, b->name);
}

// 时间排序
static int compare_mtime(const void *left, const void *right){
    const Entry *a = left;
    const Entry *b = right;
    if(a->st.st_mtim.tv_sec != b->st.st_mtim.tv_sec){
        return a->st.st_mtim.tv_sec > b->st.st_mtim.tv_sec ? -1 : 1;
    }
    if(a->st.st_mtim.tv_nsec != b->st.st_mtim.tv_nsec){
        return a->st.st_mtim.tv_nsec > b->st.st_mtim.tv_nsec ? -1 : 1;
    }
    return compare_name(left, right);
}

// 判断文件类型
static void format_mode(mode_t mode, char text[11]){
    strcpy(text, "----------");
    // 判断文件类型
    if(S_ISDIR(mode)) text[0] = 'd';        // 目录
    else if(S_ISLNK(mode)) text[0] = 'l';   // 符号链接
    else if(S_ISBLK(mode)) text[0] = 'b';   // 块设备
    else if(S_ISCHR(mode)) text[0] = 'c';   // 字符设备
    else if(S_ISFIFO(mode)) text[0] = 'p';  // 命名管道
    else if(S_ISSOCK(mode)) text[0] = 's';  // 套接字
    else if(!S_ISREG(mode)) text[0] = '?';  // 不知道的类型

    // 权限开关
    const mode_t bits[] = { S_IRUSR, S_IWUSR, S_IXUSR, S_IRGRP, S_IWGRP, S_IXGRP, S_IROTH, S_IWOTH, S_IXOTH};
    const char permission[] = "rwxrwxrwx";
    for(size_t i = 0; i < sizeof(bits) / sizeof(bits[0]); i++){
        if(mode & bits[i]) text[i + 1] = permission[i];
    }
}

// 打印位于文件名前面的信息 -l
static void printf_long_fields(const struct stat *st, const ColumnWidths *widths){
    char mode[11];
    format_mode(st->st_mode, mode);
    printf("%s %*ju ", mode, widths->links, (uintmax_t)st->st_nlink);

    // 打印 用户账户
    const struct passwd *owner = getpwuid(st->st_uid);
    if(owner) printf("%-*s ", widths->owner, owner->pw_name);        // 能查到就打印 用户名
    else printf("%-*ju ", widths->owner, (uintmax_t)st->st_uid);     // 查不到就打印 uid
    // 打印 用户组
    const struct group *group = getgrgid(st->st_gid);
    if(group) printf("%-*s ", widths->group, group->gr_name);       // 能查到就打印 组名
    else printf("%-*ju ", widths->group, (uintmax_t)st->st_gid);    // 查不到就打印 gid

    // 打印时间
    struct tm local_time;
    char modifide[32];
    if(localtime_r(&st->st_mtim.tv_sec, &local_time) == NULL || strftime(modifide, sizeof(modifide), "%b %e %H:%M", &local_time) == 0){
        strcpy(modifide, "?");
    }
    printf("%*jd %s ", widths->size, (intmax_t)st->st_size, modifide);
}

// 读取符号链接里保存的目标路径，并在链接名后打印 -> 目标路径
static bool print_linf_target(const char *full_path){
    size_t capacity = 256;
    while(1){
        // 分配 256 字节缓冲区
        char *target = malloc(capacity);
        if(target == NULL){
            perror(full_path);
            return 0;
        }
        // 读取链接中保存的路径
        ssize_t length = readlink(full_path, target, capacity);
        if(length < 0){
            perror(full_path);
            free(target);
            return 0;
        }
        if((size_t)length < capacity){
            target[length] = '\0';
            printf(" -> %s", target);
            free(target);
            return 1;
        }

        free(target);
        if(capacity > SIZE_MAX / 2){
            fprintf(stderr, "%s: 符号链接目标过长\n", full_path);
            return 0;
        }
        capacity *= 2;
    }
}

// 文件名着色
static const char *file_color(mode_t mode){
    if(S_ISDIR(mode)) return "\033[1;34m";          // 目录         蓝色1;34
    if(S_ISLNK(mode)) return "\033[1;36m";          // 符号链接     青色1;36
    if(S_ISREG(mode) && (mode & (S_IXUSR | S_IXGRP | S_IXOTH))) return "\033[1;32m";    // 至少有一个执行权限位的普通文件       绿色1;32
    if(S_ISFIFO(mode)) return "\033[33m";           // 命名管道     黄色33
    if(S_ISSOCK(mode)) return "\033[1;35m";         // 套接字文件   品红色1;35
    if(S_ISBLK(mode) || S_ISCHR(mode)) return "\033[1;33m";     // 块设备或字符设备     黄色
    return NULL;
}

// 输出函数
static bool printf_Entry(const char *name, const char *full_path, const struct stat *st, 
                        const Options *options, const ColumnWidths *widths){
    // 判断 -i
    if(options->inode){
        printf("%*ju ", widths->inode, (uintmax_t)st->st_ino);
    }
    // 判断 -s
    if(options->blocks){
        uintmax_t blocks = (uintmax_t)st->st_blocks;
        printf("%*ju ", widths->blocks, blocks_to_kib(blocks));
    }
    // 判断 -l
    if(options->long_form){
        printf_long_fields(st, widths);
    }
    // 上色
    const char *color = options->color ? file_color(st->st_mode) : NULL;
    if(color) fputs(color, stdout);
    fputs(name, stdout);
    if(color) fputs("\033[0m", stdout);

    bool success = 1;
    if(options->long_form && S_ISLNK(st->st_mode)) success = print_linf_target(full_path);
    putchar('\n');
    return success;
}

// 读取指定目录，把目录项收集起来，再逐行打印名字
bool list_directory(const char *path, const Options *options, bool show_header, 
                    bool *printed, const DirectoryAncestor *parent){
    DIR *dir = opendir(path);
    if(dir == NULL){
        perror(path);
        return 0;
    }

    // -R 的目录循环检查
    DirectoryAncestor current = {.parent = parent};     // 把当前记录连到上一层
    if(options->recursive){
        struct stat st;
        if(fstat(dirfd(dir), &st) != 0){        // 获取已打开目录的身份
            perror(path);
            closedir(dir);
            return false;
        }
        current.device = st.st_dev;
        current.inode = st.st_ino;
        // 沿着祖先链逐个比较
        for(const DirectoryAncestor *ancestor = parent; ancestor; ancestor = ancestor->parent){
            if(ancestor->device == current.device && ancestor->inode == current.inode){
                fprintf(stderr, "%s: 检测到目录循环\n", path);
                closedir(dir);
                return false;
            }
        }
    }

    // 准备存放目录项的数组
    Entry *entries = NULL;                  // 保存目录项
    size_t count = 0;                       // 记录已经保存了多少个目录项
    size_t capacity = 0;                    // 记录已分配的空间能容纳多少个目录项
    int failed = 0;                         // 记录出错
    size_t path_length = strlen(path);      // 记录目录路径 path 的字节数
    const char *separator = path[path_length - 1] == '/' ? "" : "/";    //	检查 path 的最后一个字符

    // 在循环里读取下一个目录项
    while(1){
        errno = 0;
        struct dirent *entry = readdir(dir);
        if(entry == NULL){
            if(errno != 0){
                perror(path);
                failed = 1;
            }
            break;
        }
        // 过滤以'.' 开头的文件名 -a
        if(!options->all && entry->d_name[0] == '.'){
            continue;
        }
        // 目录名长度
        size_t name_length = strlen(entry->d_name);
        // 判断溢出，-2 是为了给可能需要的 / 和字符串末尾的 '\0' 各留 1 字节
        if(name_length > SIZE_MAX - path_length - 2){
            fprintf(stderr, "%s:路径过长\n", path);
            failed = 1;
            break;
        }

        // 计算,分配, 写入内存空间
        size_t full_length = path_length + name_length + 2;
        char *full_path = malloc(full_length);
        if(full_path == NULL){
            perror(path);
            failed = 1;
            break;
        }
        snprintf(full_path, full_length, "%s%s%s", path, separator, entry->d_name);

        // 读取当前目录项的文件属性，并保存到 item.st 中
        Entry item;
        if(lstat(full_path, &item.st) != 0){
            perror(full_path);
            free(full_path);
            failed = 1;
            continue;
        }

        // 扩充数组
        if(count == capacity){
            // 判断溢出
            if(capacity > SIZE_MAX / sizeof(*entries) / 2){
                fprintf(stderr, "%s:目录项过多\n", path);
                failed = 1;
                free(full_path);
                break;
            }
            // 扩充
            size_t new_capacity = capacity == 0 ? 8 : capacity * 2;
            Entry *grown = realloc(entries, new_capacity * sizeof(*entries));
            if(grown == NULL){
                perror(path);
                free(full_path);
                failed = 1;
                break;
            }
            entries = grown;
            capacity = new_capacity;
        }
        // 复制文件名
        item.name = strdup(entry->d_name);
        if(item.name == NULL){
            perror(path);
            failed = 1;
            free(full_path);
            break;
        }
        item.full_path = full_path;
        entries[count++] = item;
    }

    if(closedir(dir) != 0){
        perror(path);
        failed = 1;
    }

    // 正序
    if(count > 1){
        qsort(entries, count, sizeof(*entries), options->time_sort ? compare_mtime : compare_name);
    }
    // 倒序 -r
    if(options->reverse){
        for(size_t i = 0; i < count / 2; i++){
            size_t j = count - 1 - i;
            Entry saved = entries[i];
            entries[i] = entries[j];
            entries[j] = saved;
        }
    }

    // 每次调用只测量当前目录的列宽
    ColumnWidths widths = meansure_columns(entries, count, options);
    if(show_header){
        if(*printed) putchar('\n');
        printf("%s:\n", path);
        *printed = true;
    }

    // -s 和 -l 共用目录占用量合计 total
    if(options->blocks || options->long_form){
        uintmax_t total_blocks = 0;
        for(size_t i = 0; i < count; i++){
            total_blocks += (uintmax_t)entries[i].st.st_blocks;
        }
        printf("total %ju\n", blocks_to_kib(total_blocks));
        *printed = true;
    }

    // 打印
    for(size_t i = 0; i < count; i++){
        if(!printf_Entry(entries[i].name, entries[i].full_path, &entries[i].st, options, &widths)) failed = 1;
        *printed = true;
    }

    // 按当前排序顺序递归。-a 可以显示 . 和 .. ，递归仍然跳过
    if(options->recursive){
        for(size_t i = 0; i < count; i++){
            if(!S_ISDIR(entries[i].st.st_mode) || strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0) continue;
            if(!list_directory(entries[i].full_path, options, true, printed, &current)) failed = 1;
        }
    }

    // 释放内存
    for(size_t i = 0; i < count; i++){
        free(entries[i].name);
        free(entries[i].full_path);
    }

    // 收尾
    free(entries);
    return !failed;
}

int main(int argc, char *argv[]){
    Options options = {.color = isatty(STDOUT_FILENO)};     // 根据标准输出是否指向终端来决定是否着色
    int c;
    // getopt 读出 -alRtrish 的字母
    while((c = getopt(argc, argv, "alRtrish")) != -1){
        switch (c){
        case 'a': options.all = 1;          break;      // -a
        case 'l': options.long_form = 1;    break;      // -l
        case 'R': options.recursive = 1;    break;      // -R
        case 't': options.time_sort = 1;    break;      // -t
        case 'r': options.reverse = 1;      break;      // -r
        case 'i': options.inode = 1;        break;      // -i
        case 's': options.blocks = 1;       break;      // -s
        case 'h': options.human = 1;        break;      // -h(还没写)
        default:
            fprintf(stderr, "用法: %s [-alRtris] [路径...]\n", argv[0]);
            return 1;
        }
    }

    int status = 0;
    bool printed = false;
    const ColumnWidths single_file_widths = {0};        // 提供最小列宽

    if(optind == argc){                         // 没有读到字符
        if(!list_directory(".", &options, options.recursive, &printed, NULL)) status = 1;
    }else{
        for(int i = optind; i < argc; i++){
            const char *path = argv[i];
            struct stat st;

            if(lstat(path, &st) != 0){          // 用 lstat() 读属性
                perror(path);
                status = 1;
                continue;
            }

            // 检查文件类型
            if(S_ISDIR(st.st_mode)){
                bool show_header = options.recursive || argc - optind > 1;
                if(!list_directory(path, &options, show_header, &printed, NULL)) status = 1;
            }else{
                if(!printf_Entry(path, path, &st, &options, &single_file_widths)) status = 1;
                printed = true;
            }
        }
    }
    if(fflush(stdout) == EOF || ferror(stdout)){
        fprintf(stderr, "my_ls: 标准输出写入失败\n");
        status = 1;
    }

return status;
}
