#define _POSIX_C_SOURCE 200809L

#include<stdio.h>
#include<stdlib.h>
#include<stdbool.h>
#include<stdint.h>
#include<string.h>
#include<unistd.h>
#include<dirent.h>
#include<errno.h>
#include<sys/stat.h>

// 已实现 -a -t -r -i 
// -s 后直接传普通文件时，你的程序会报 Not a directory，系统 ls 会显示该文件的占用量

// 判断调用的函数
typedef struct{
    bool all, long_form, recursive, time_sort, reverse, inode, blocks, human;
    bool color;
} Options;


typedef struct {
    char *name;
    struct stat st;
} Entry;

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

static void format_mode(mode_t mode, char text[11]){

}

static void printf_long_fields(const struct stat *st){
    
}

// 用于打印
static void printf_Entry(const char *name, const struct stat *st, const Options *options){
    // 判断 -i
    if(options->inode){
        printf("%ju ", (uintmax_t)st->st_ino);
    }
    // 判断 -s
    if(options->blocks){
        uintmax_t blocks = (uintmax_t)st->st_blocks;
        printf("%ju ", blocks / 2 + blocks % 2);
    }
    if(options->long_form){

    }
    puts(name);
}

// 读取指定目录，把目录项收集起来，再逐行打印名字
int list_directory(const char *path, const Options *options){
    DIR *dir = opendir(path);
    if(dir == NULL){
        perror(path);
        return 1;
    }

    // 准备存放目录项的数组
    Entry *entries = NULL;
    size_t count = 0;
    size_t capacity = 0;
    int failed = 0;
    size_t path_length = strlen(path);
    const char *separator = path[path_length - 1] == '/' ? "" : "/";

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
        // 过滤以'.' 开头的文件名
        if(!options->all && entry->d_name[0] == '.'){
            continue;
        }

        size_t name_length = strlen(entry->d_name);

        // 判断溢出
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
        free(full_path);

        // 扩充数组
        if(count == capacity){
            // 判断溢出
            if(capacity > SIZE_MAX / sizeof(*entries) / 2){
                fprintf(stderr, "%s:目录项过多\n", path);
                failed = 1;
                break;
            }
            // 扩充
            size_t new_capacity = capacity == 0 ? 8 : capacity * 2;
            Entry *grown = realloc(entries, new_capacity * sizeof(*entries));
            if(grown == NULL){
                perror(path);
                failed = 1;
                break;
            }
            entries = grown;
            capacity = new_capacity;
        }

        item.name = strdup(entry->d_name);
        if(item.name == NULL){
            perror(path);
            failed = 1;
            break;
        }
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

    // 判断 -s 打印 total
    if(options->blocks){
        uintmax_t total_blocks = 0;
        for(size_t i = 0; i < count; i++){
            total_blocks += (uintmax_t)entries[i].st.st_blocks;
        }
        printf("total %ju\n", total_blocks / 2 + total_blocks % 2);
    }

    // 打印
    for(size_t i = 0; i < count; i++){
        printf_Entry(entries[i].name, &entries[i].st, options);
        free(entries[i].name);
    }

    // 收尾
    free(entries);
    return failed;
}

int main(int argc, char *argv[]){
    Options options = {0};
    int c;
    // 判断
    while((c = getopt(argc, argv, "alRtrish")) != -1){
        switch (c){
        case 'a': options.all = 1; break;
        case 'l': options.long_form = 1; break;
        case 'R': options.recursive = 1; break;
        case 't': options.time_sort = 1; break;
        case 'r': options.reverse = 1; break;
        case 'i': options.inode = 1; break;
        case 's': options.blocks = 1; break;
        case 'h': options.human = 1; break;
        default:
            fprintf(stderr, "用法: %s [-alRtris] [路径...]\n", argv[0]);
            return 1;
        }
    }

    int status = 0;

    if(optind == argc){
        status = list_directory(".", &options);
    }else{
        for(int i = optind; i < argc; i++){
            const char *path = argv[i];
            struct stat st;

            if(lstat(path, &st) != 0){
                perror(path);
                status = 1;
                continue;
            }

            // 检查文件类型
            if(S_ISDIR(st.st_mode)){
                if(argc - optind > 1) printf("%s:\n", path);
                if(list_directory(path, &options) != 0) status = 1;
            }else{
                printf_Entry(path, &st, &options);
            }
        }
    }
    return status;
}
