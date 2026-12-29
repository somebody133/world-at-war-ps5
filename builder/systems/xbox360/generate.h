#pragma once
// The recompile, in memory: an Xbox 360 executable in, the C++ of it out. The
// steps and their results are those of the PC build (XenonAnalyse,
// tools/intext_switch_tables.py, XenonRecomp, tools/genshared.py), file for file.
#include "../../core/system.h"

#include <cstdint>
#include <string>
#include <vector>

namespace generate
{
    // The SHA-256 of the program itself, unpacked, so that it is the same however the file is packed. False for a
    // file that is still encrypted: this builder has no key and takes only what its owner has decrypted.
    bool Fingerprint(const std::vector<uint8_t>& xex, std::string& hash, std::string& error);

    struct Result
    {
        Tree tree;                  // the C++ and its headers
        std::string switchTables;   // the TOML the recompiler was given
        int tables = 0;             // how many
    };

    // `config` is the title's XenonRecomp configuration, `context` the
    // ppc_context.h it uses and `sharedHeader` the opening of
    // ppc_recomp_shared.h (all three are the kit's).
    bool Run(const std::vector<uint8_t>& xex, const std::string& config, const std::string& context,
             const std::string& sharedHeader, Result& result, std::string& error);

    // The dispatches XenonAnalyse does not know, added to `tables`.
    bool AddInTextTables(const std::vector<uint8_t>& image, uint32_t base, std::string& tables, std::string& error);
    // Writes ppc_recomp_shared.h of the tree.
    void WriteSharedHeader(Tree& tree, const std::string& opening);
}
