#include "BML/BML.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static int fail(const char *msg) {
    fprintf(stderr, "BmlCAbiLinkTest failure: %s\n", msg);
    return 1;
}

int main(void) {
    int major = -1;
    int minor = -1;
    int patch = -1;
    const char *versionStr = NULL;
    wchar_t *wide = NULL;
    char *roundTrip = NULL;
    wchar_t **wideArray = NULL;
    char *stripped = NULL;
    char *drive = NULL;
    char *dir = NULL;
    char *tempRoot = NULL;
    char *testDir = NULL;
    char *emptyPath = NULL;
    char *dataPath = NULL;
    char *subDir = NULL;
    uint8_t *bytes = NULL;
    size_t byteSize = 99u;
    char **items = NULL;
    size_t itemCount = 99u;
    int status = 0;

    BML_GetVersion(&major, &minor, &patch);
    versionStr = BML_GetVersionString();
    if (major < 0 || minor < 0 || patch < 0 || versionStr == NULL || versionStr[0] == '\0')
        return fail("invalid loader version");

    /* Explicit UTF-8 <-> UTF-16 conversion and matching free helpers */
    wide = BML_Utf8ToUtf16("BML \xE4\xB8\xAD\xE6\x96\x87");
    if (wide == NULL)
        return fail("BML_Utf8ToUtf16 returned null");
    if (BML_HashWString(wide) == 0u) {
        BML_FreeWString(wide);
        return fail("BML_HashWString returned zero");
    }
    roundTrip = BML_Utf16ToUtf8(wide);
    if (roundTrip == NULL || strcmp(roundTrip, "BML \xE4\xB8\xAD\xE6\x96\x87") != 0) {
        BML_FreeWString(wide);
        BML_FreeString(roundTrip);
        return fail("UTF-8/UTF-16 round-trip mismatch");
    }
    BML_FreeString(roundTrip);
    BML_FreeWString(wide);

    /* Retained BML_FreeWStringArray ownership check */
    wideArray = (wchar_t **)BML_Calloc(2u, sizeof(wchar_t *));
    if (wideArray == NULL)
        return fail("BML_Calloc failed for wideArray");
    wideArray[0] = BML_Utf8ToUtf16("alpha");
    wideArray[1] = BML_Utf8ToUtf16("beta");
    if (wideArray[0] == NULL || wideArray[1] == NULL) {
        BML_FreeWStringArray(wideArray, 2u);
        return fail("BML_Utf8ToUtf16 failed for array element");
    }
    BML_FreeWStringArray(wideArray, 2u);
    BML_FreeWStringArray(NULL, 0u);

    /* Terminal ANSI escape stripping */
    stripped = BML_StripAnsiCodes("\x1b[31mhello\x1b[0m");
    if (stripped == NULL || strcmp(stripped, "hello") != 0) {
        BML_FreeString(stripped);
        return fail("BML_StripAnsiCodes mismatch");
    }
    BML_FreeString(stripped);

    /* Lexical UTF-8 drive/directory split */
    {
        char *soloDrive = BML_GetDriveUtf8("C:/Games/Ballance/file.txt");
        if (soloDrive == NULL)
            return fail("BML_GetDriveUtf8 returned null");
        if (!BML_GetDriveAndDirectoryUtf8("C:/Games/Ballance/file.txt", &drive, &dir)) {
            BML_FreeString(soloDrive);
            BML_FreeString(drive);
            BML_FreeString(dir);
            return fail("BML_GetDriveAndDirectoryUtf8 failed");
        }
        if (drive == NULL || dir == NULL || strcmp(drive, soloDrive) != 0 ||
            strstr(dir, "Games") == NULL || strstr(dir, "Ballance") == NULL) {
            BML_FreeString(soloDrive);
            BML_FreeString(drive);
            BML_FreeString(dir);
            return fail("BML_GetDriveAndDirectoryUtf8 split mismatch");
        }
#ifdef _WIN32
        if (strcmp(drive, "C:") != 0) {
            BML_FreeString(soloDrive);
            BML_FreeString(drive);
            BML_FreeString(dir);
            return fail("BML_GetDriveAndDirectoryUtf8 Win32 drive mismatch");
        }
#endif
        BML_FreeString(soloDrive);
        BML_FreeString(drive);
        BML_FreeString(dir);
    }

    /* UTF-8 filesystem, binary read (0-byte & non-empty), and Ex listing */
    tempRoot = BML_GetTempPathUtf8();
    if (tempRoot == NULL || tempRoot[0] == '\0') {
        BML_FreeString(tempRoot);
        return fail("BML_GetTempPathUtf8 failed");
    }
    testDir = BML_CombinePathUtf8(tempRoot, "bml-c-abi-link-\xE6\xB5\x8B\xE8\xAF\x95");
    BML_FreeString(tempRoot);
    if (testDir == NULL)
        return fail("BML_CombinePathUtf8 failed");
    BML_DeleteDirectoryUtf8(testDir);
    if (!BML_CreateFileTreeUtf8(testDir)) {
        BML_FreeString(testDir);
        return fail("BML_CreateFileTreeUtf8 failed");
    }

    subDir = BML_CombinePathUtf8(testDir, "sub");
    emptyPath = BML_CombinePathUtf8(testDir, "empty.bin");
    dataPath = BML_CombinePathUtf8(testDir, "data.bin");
    if (!subDir || !emptyPath || !dataPath) {
        BML_FreeString(subDir);
        BML_FreeString(emptyPath);
        BML_FreeString(dataPath);
        BML_DeleteDirectoryUtf8(testDir);
        BML_FreeString(testDir);
        return fail("failed to build test paths");
    }

    if (!BML_CreateDirectoryUtf8(subDir))
        return fail("BML_CreateDirectoryUtf8 failed");

    if (!BML_WriteBinaryFileUtf8(emptyPath, NULL, 0u))
        return fail("BML_WriteBinaryFileUtf8 empty failed");
    if (BML_ReadBinaryFileUtf8(emptyPath, &bytes, &byteSize) != 0 || bytes != NULL || byteSize != 0u)
        return fail("BML_ReadBinaryFileUtf8 zero-byte contract mismatch");

    {
        const uint8_t payload[4] = {0x10u, 0x20u, 0x30u, 0x40u};
        if (!BML_WriteBinaryFileUtf8(dataPath, payload, sizeof(payload)))
            return fail("BML_WriteBinaryFileUtf8 payload failed");
        if (!BML_ReadBinaryFileUtf8(dataPath, &bytes, &byteSize) || bytes == NULL ||
            byteSize != sizeof(payload) || memcmp(bytes, payload, sizeof(payload)) != 0) {
            BML_Free(bytes);
            return fail("BML_ReadBinaryFileUtf8 payload mismatch");
        }
        BML_Free(bytes);
        bytes = NULL;
    }

    status = BML_ListFilesUtf8Ex(testDir, "*.bin", &items, &itemCount);
    if (status != BML_OK || items == NULL || itemCount != 2u) {
        BML_FreeStringArray(items, itemCount);
        return fail("BML_ListFilesUtf8Ex failed");
    }
    BML_FreeStringArray(items, itemCount);
    items = NULL;
    itemCount = 0u;

    status = BML_ListDirectoriesUtf8Ex(testDir, "*", &items, &itemCount);
    if (status != BML_OK || items == NULL || itemCount != 1u || strcmp(items[0], "sub") != 0) {
        BML_FreeStringArray(items, itemCount);
        return fail("BML_ListDirectoriesUtf8Ex failed");
    }
    BML_FreeStringArray(items, itemCount);

    BML_DeleteDirectoryUtf8(testDir);
    BML_FreeString(subDir);
    BML_FreeString(emptyPath);
    BML_FreeString(dataPath);
    BML_FreeString(testDir);
    return 0;
}
