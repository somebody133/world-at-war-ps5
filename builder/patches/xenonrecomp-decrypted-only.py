#!/usr/bin/env python3
"""XenonRecomp for decrypted executables only: takes the console's key, AES and every use of them out, and checks the sizes
a file claims. Run on XenonRecomp's folder after xenonrecomp-in-memory.patch. A script and not a patch, since a patch would
quote what it removes."""
import re, sys
from pathlib import Path

root = Path(sys.argv[1]) / "XenonUtils"
def change(name, *steps):
    text = (root / name).read_text()
    for what, new in steps:
        text, count = re.subn(what, lambda _: new, text, flags=re.S)
        if count != 1: sys.exit(f"{name}: found {count} times, not once: {what}")
    (root / name).write_text(text)

change("xex.h", (r"inline constexpr uint8_t Xex2RetailKey[^\n]*\ninline constexpr uint8_t AESBlankIV[^\n]*\n\n?", ""))
change("CMakeLists.txt", (r'    "\$\{THIRDPARTY_ROOT\}/tiny-AES-c/aes\.c"\n', ""), (r'        "\$\{THIRDPARTY_ROOT\}/tiny-AES-c"\n', ""))
change("xex.cpp",
    (r"#include <aes\.hpp>\n", "#include <algorithm>\n"),
    (r"        std::unique_ptr<uint8_t\[\]> decryptedData;.*?(?=        if \(fileFormatInfo->compressionType == XEX_COMPRESSION_NONE\))",
     """        // Only an executable its owner has already decrypted: there is no console key here.
        if (fileFormatInfo->encryptionType != XEX_ENCRYPTION_NONE || header->headerSize > dataSize)
            return {};
        const uint8_t* srcData = data + header->headerSize;
        const size_t srcSize = dataSize - header->headerSize;

"""),
    (r"memcpy\(result\.get\(\), srcData, imageSize\);", "memcpy(result.get(), srcData, std::min(imageSize, srcSize));"),
    (r"            for \(size_t i = 0; i < numBlocks; i\+\+\)\n            \{\n                imageSize \+= blocks\[i\]\.dataSize \+ blocks\[i\]\.zeroSize;\n            \}\n\n            result = std::make_unique<uint8_t\[\]>\(imageSize\);\n",
     """            size_t stored = 0;
            for (size_t i = 0; i < numBlocks; i++)
            {
                imageSize += blocks[i].dataSize + blocks[i].zeroSize;
                stored += blocks[i].dataSize;
            }
            if (stored > srcSize)
                return {};

            result = std::make_unique<uint8_t[]>(std::max<size_t>(imageSize, security->imageSize));
"""),
    (r"                const uint8_t\* pNext = p \+ blocks->blockSize;\n",
     """                if (blocks->blockSize < 24 || blocks->blockSize > size_t(exeBuffer + exeLength - p))
                    return {};
                const uint8_t* pNext = p + blocks->blockSize;
"""),
    (r"                while \(true\) *\n(                \{\n                    const size_t chunkSize = \(p\[0\] << 8\) \| p\[1\];\n                    p \+= 2;\n\n                    if \(!chunkSize\)\n                        break;\n)",
     """                while (p + 2 <= pNext)
                {
                    const size_t chunkSize = (p[0] << 8) | p[1];
                    p += 2;

                    if (!chunkSize)
                        break;
                    if (chunkSize > size_t(pNext - p))
                        return {};
"""))
change("xex_patcher.cpp",
    (r"#include <aes\.hpp>\n", ""),
    (r"    // Decrypt the keys and validate that the patch.*?(?=    // Don't process the rest of the patch\.)",
     """    // There is no console key here: both files have to be decrypted already.

    const Xex2SecurityInfo *originalSecurityInfo = (const Xex2SecurityInfo *)(&xexBytes[xexHeader->securityOffset]);

"""),
    (r"    if \(fileFormatInfo->encryptionType == XEX_ENCRYPTION_NORMAL\)\n    \{.*?\n    \}\n    else if \(fileFormatInfo", "    if (fileFormatInfo"),
    (r"    if \(patchFileFormatInfo->encryptionType == XEX_ENCRYPTION_NORMAL\)\n    \{.*?\n    \}\n    else if \(patchFileFormatInfo", "    if (patchFileFormatInfo"),
    (r"// Decrypt base XEX if necessary\.", "// The base XEX."), (r"// Copy and decrypt patch data if necessary\.", "// Copy the patch data."))
