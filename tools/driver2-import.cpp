#include "disc/driver2.h"
#include <cstdio>
#include <exception>
#include <fcntl.h>
#include <unistd.h>

int main(int argc, char** argv) {
    if (argc < 3 || argc > 4) {
        fprintf(stderr,"Usage: driver2-import DATA_DIRECTORY DISC_IMAGE [OTHER_DISC_IMAGE]\n");
        return 2;
    }
    for (int i=2; i<argc; ++i) {
        int fd = open(argv[i], O_RDONLY);
        if (fd < 0) { perror(argv[i]); return 1; }
        try {
            const int number = Driver2::importDisc(fd, argv[1]);
            printf("Installed Driver 2 disc %d.\n", number);
        } catch (const std::exception& error) {
            fprintf(stderr,"%s: %s\n",argv[i],error.what());
            close(fd); return 1;
        }
        close(fd);
    }
}
