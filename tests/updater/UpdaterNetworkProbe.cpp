#include "UpdaterNetwork.h"

#include <iostream>

int wmain(int argc, wchar_t **argv) {
    if (argc != 2 && argc != 3)
        return 2;
    std::string body = "old";
    const auto result = argc == 2
        ? bmlupdater::HttpGetUtf8(argv[1], body)
        : bmlupdater::HttpDownloadFile(argv[1], argv[2]);
    if (!result.ok) {
        if (argc == 2 && !body.empty())
            return 3;
        std::cerr << result.message;
        return 1;
    }
    if (argc == 2)
        std::cout << body;
    return 0;
}
