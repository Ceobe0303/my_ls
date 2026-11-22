#define _POSIX_C_SOURCE 200809L

#include<stdio.h>
#include<unistd.h>
#include<stdbool.h>
#include<dirent.h>
#include<errno.h>

typedef struct{
    bool all, long_form, recursive, time_sort, reverse, inode, blocks, human;
    bool color;
} Options;

int list_directory(const char *path, bool show_all){
    DIR *dir = opendir(path);
    if(dir == NULL){
        perror(path);
        return 1;
    }

    errno = 0;
    struct dirent *entry;
    while((entry = readdir(dir)) != NULL){
        if(!show_all && entry->d_name[0] == '.') continue;
        puts(entry->d_name);
        errno = 0;
    }

    int failed = 0;
    if(errno != 0){
        perror(path);
        failed = 1;
    }

    if(closedir(dir) != 0){
        perror(path);
        failed = 1;
    }
    return failed;
}

int main(int argc, char *argv[]){
    Options options = {0};
    int c;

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
        status = list_directory(".", options.all);
    }else{
        for(int i = optind; i < argc; i++){
            if(argc - optind > 1) printf("%s:\n", argv[i]);
            if(list_directory(argv[i],options.all) != 0) status = 1;
        }
    }
    return status;
}
