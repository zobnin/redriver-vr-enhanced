#include "import.h"
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>

int main(int argc, char** argv) {
    if (argc < 3 || argc > 4) {
        fprintf(stderr, "Usage: driver1-import <Driver BIN/ISO> <port data directory> [Chicago LEV or Driver 2 disc 1]\n");
        return 2;
    }
    int fd = open(argv[1], O_RDONLY);
    if (fd < 0) { perror(argv[1]); return 1; }
    auto error = Driver1::importDisc(fd, argv[2], argc == 4 ? argv[3] : "");
    close(fd);
    if (!error.empty()) { fprintf(stderr, "%s\n", error.c_str()); return 1; }
    puts("Imported Driver cities, the desert track, driving games and Undercover.");
    return 0;
}
