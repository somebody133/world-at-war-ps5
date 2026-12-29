// tools/genshared.py.
#include "generate.h"

#include <algorithm>
#include <set>
#include <string_view>

namespace
{
    bool First(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }
    bool Digit(char c) { return c >= '0' && c <= '9'; }
    bool Word(char c) { return First(c) || Digit(c); }
    bool Code(const std::string& name) { return name.ends_with(".cpp"); }

    using Names = std::set<std::string_view>;

    // (?:PPC_FUNC_IMPL|PPC_WEAK_FUNC)\((name)\)
    void Definitions(std::string_view s, std::string_view macro, Names& out)
    {
        for (size_t at = 0; (at = s.find(macro, at)) != s.npos;)
        {
            const size_t from = at + macro.size();
            size_t end = from;
            while (end < s.size() && Word(s[end])) end++;
            if (end > from && First(s[from]) && end < s.size() && s[end] == ')') out.insert(s.substr(from, end - from));
            at = from;
        }
    }

    // \b(name)\(ctx, base\)
    void Calls(std::string_view s, Names& out)
    {
        constexpr std::string_view kCall = "(ctx, base)";
        for (size_t at = 0; (at = s.find(kCall, at)) != s.npos; at += kCall.size())
        {
            size_t from = at;
            while (from > 0 && Word(s[from - 1])) from--;
            if (from < at && First(s[from])) out.insert(s.substr(from, at - from));
        }
    }

    // \{ 0x[0-9A-F]+, (name) \}
    void Mapped(std::string_view s, Names& out)
    {
        constexpr std::string_view kOpen = "{ 0x";
        for (size_t at = 0; (at = s.find(kOpen, at)) != s.npos;)
        {
            at += kOpen.size();
            size_t p = at;
            while (p < s.size() && (Digit(s[p]) || (s[p] >= 'A' && s[p] <= 'F'))) p++;
            if (p == at || s.substr(p, 2) != ", ") continue;
            const size_t from = p += 2;
            while (p < s.size() && Word(s[p])) p++;
            if (p > from && First(s[from]) && s.substr(p, 2) == " }") out.insert(s.substr(from, p - from));
        }
    }
}

void generate::WriteSharedHeader(Tree& tree, const std::string& opening)
{
    Names names;
    for (const auto& [name, text] : tree)
    {
        if (!Code(name)) continue;
        Definitions(text, "PPC_FUNC_IMPL(", names);
        Definitions(text, "PPC_WEAK_FUNC(", names);
        Calls(text, names);
        Mapped(text, names);
    }
    names.erase("PPC_CALL_INDIRECT_FUNC");
    std::string out = opening;
    for (const std::string_view name : names) (((out += "PPC_FUNC(") += name) += ");\n");
    out += "}\n";
    tree["ppc_recomp_shared.h"] = std::move(out);
}
