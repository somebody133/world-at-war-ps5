// Saved games.
//
// The title's save system is two steps. Memcard_* asks XContentCreate to mount
// a content package as a lettered drive -- "save0:" -- and then opens
// "save0:\savegame.svg" with the ordinary file API and writes it like any other
// file. Reporting no device is what puts the save-device prompt in front of the
// player before every level.
//
// A package on the console is an STFS container, a signed archive with the save
// inside it. Nothing here writes that format: a package is a directory under
// `saves/`, and mounting it is just an entry in the file layer's device table.
// The title never looks inside the container -- it only asks XAM to mount one
// and then reads and writes files through the drive letter -- so a directory is
// enough for it to save, load and delete.
//
// Downloadable content is the other kind of package, and the other way round:
// a map pack is a package the player bought, read-only, which the multiplayer
// lists (XamContentCreateEnumerator, type 2), mounts ("mappack1:", "dlc1:")
// and reads fastfiles out of. Those are the player's own files from their
// console, kept in a `dlc` folder as the console has them, and read where
// they lie (volume.h, docs/dlc.md).
#include <algorithm>
#include <ppc_recomp_shared.h>
#include "title.h"
#include "kernel.h"
#include "last_error.h"
#include "objects.h"
#include "volume.h"
#include "content_route.h"
#include "content_names.h"
#include "save_mend.h"
#include "../guest.h"
#include "../log.h"
#include "../env.h"
#include "../console.h"
#include "../../launcher/disc.h"
#include "../first_run_safe_area.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

using namespace kernel;
namespace fs = std::filesystem;

namespace
{
    // XCONTENT_DATA, as the title builds it: the device it chose, what kind of
    // content this is, a display name for the dashboard and the name on disk.
    constexpr uint32_t kContentDeviceId   = 0;
    constexpr uint32_t kContentType       = 4;
    constexpr uint32_t kContentFileName   = 264;
    constexpr uint32_t kContentFileMax    = 42;

    // XCONTENTFLAG_*: the low nibble of the flags is a create disposition, the
    // same idea as NT's.
    constexpr uint32_t kCreateNew = 1, kCreateAlways = 2, kOpenExisting = 3,
                       kOpenAlways = 4, kTruncate = 5;

    std::string GuestString(uint32_t address, size_t limit)
    {
        if (!address) return {};
        const char* p = reinterpret_cast<const char*>(guest::Base() + address);
        size_t n = 0;
        while (n < limit && p[n]) n++;
        return std::string(p, n);
    }

    // The name goes on the host filesystem, so it may only be a name.
    using content::SafeName;

    // Memcard_InitializeSystem keeps the device each controller saved to in a
    // table of one word per controller, and everything else asks that table
    // first: a zero there means "nobody has chosen yet", which is the state the
    // save-device prompt exists to get out of. On the console the choice is
    // remembered in the player's profile, so it is made once ever; here the
    // table starts empty on every launch, so the prompt would come back on every
    // launch. There is only one device to choose, so choose it.
    constexpr uint32_t kDeviceTable = T_DATA_DeviceTable;
    constexpr uint32_t kControllers = 4;

    bool ChooseDeviceForPlayer()
    {
        static const bool on = !env::Flag("MW2_NO_AUTO_SAVE_DEVICE");
        return on;
    }

    // A clearing disposition means the title wants the package empty to write a
    // new save into. Deleting the old one outright is what the console does,
    // but it opens a window as long as the title's own write in which the
    // player has no save at all -- and on Android the low memory killer can
    // take the process away inside it, which costs a campaign. The old package
    // moves aside instead, one generation deep, so some whole save is always on
    // disk under one name or the other.
    //
    // Nothing reads the backup back by itself where the save is the title's own
    // format and nothing here has taken it apart. Where it has (a title with
    // T_SAVE_FILE_NAME in title.h: World at War's), a package the title cannot
    // read is put right as it is mounted, and the backup takes its place when
    // it is whole (MendSave). Elsewhere recovery is renaming "<name>.bak" back
    // over "<name>".
    void RotatePackage(const fs::path& package)
    {
        std::error_code ec;
        fs::path backup = package;
        backup += ".bak";

        fs::remove_all(backup, ec);
        ec.clear();
        fs::rename(package, backup, ec);
        if (!ec)
        {
            LOGK("content: kept the previous %s as %s", package.filename().string().c_str(),
                 backup.filename().string().c_str());
            return;
        }

        // Could not move it aside, and the title still needs the name empty.
        LOGW("content: cannot keep a backup of %s (%s); emptying it in place",
             package.string().c_str(), ec.message().c_str());
        ec.clear();
        fs::remove_all(package, ec);
    }

#ifdef T_SAVE_FILE_NAME
    // The title's save file as title.h has taken it apart.
    constexpr kernel::save::Layout kSaveLayout{ T_SAVE_FILE_NAME, T_SAVE_FILE_VERSION, T_SAVE_FILE_HEADER,
                                                T_SAVE_FILE_LENGTH_A, T_SAVE_FILE_LENGTH_B,
                                                T_SAVE_FILE_MAX_A, T_SAVE_FILE_MAX_B };

    // A package of the save the title cannot read back, the file of a write that
    // was cut short or of a checkpoint written before its second half was made
    // (checkpoint_save.cpp), is moved aside before the title mounts it, and the
    // backup takes its place when it is whole: the title then loads the save
    // before, where it would have ended the level with "Unable to read from
    // memory device" at every Resume Game. When there is no backup the title
    // finds no save, which it meets as a player who has not saved yet.
    void MendSave(const fs::path& package, bool reading)
    {
        const save::Mended mended = save::Mend(kSaveLayout, package, reading);
        if (!mended.note.empty()) LOGW("content: %s", mended.note.c_str());
    }
#endif

    // XCONTENTTYPE_MARKETPLACE: what a downloaded map pack is.
    constexpr uint32_t kMarketplaceContent = 2;
    constexpr uint32_t kContentDisplayName = 8, kContentDisplayMax = 128;
    constexpr uint32_t kContentDataSize = 0x134;

    // XCONTENTTYPE_INSTALLER: what a title update is, which the console keeps
    // under Content\0000000000000000\<title>\000B0000.
    constexpr uint32_t kTitleUpdate = 0x000B0000;

    struct Downloaded
    {
        std::string name;               // as XCONTENT_DATA names it
        std::shared_ptr<ReadVolume> volume;
    };

    struct Packages
    {
        std::vector<Downloaded> content;
        // The names the packages are listed under (content_names.h), and
        // what was found in the folders and not used, one sentence each: a
        // pack the title needs that is not among `content` is accounted for
        // from these (ReportRequiredPacks).
        content::Names names;
        std::vector<std::string> refused;
        // The title update's packages, for a build of its executable, and
        // which of them is in use: a console has one, a copied folder may
        // have several (one a pressing of the disc), and the one that fits
        // this disc is found by trying (NextTitleUpdate).
        std::vector<std::shared_ptr<ReadVolume>> updates;
        size_t inUse = 0;
        const std::shared_ptr<ReadVolume>& Update() const
        {
            static const std::shared_ptr<ReadVolume> none;
            return inUse < updates.size() ? updates[inUse] : none;
        }
    };

    // A package as the log names it: the name the console shows, and the file.
    std::string Described(const ReadVolume& volume, const std::string& where)
    {
        std::string shown;
        for (const char16_t c : volume.Header().displayName)
            if (c >= 0x20 && c < 0x7F) shown += char(c);
        return shown.empty() ? where : shown + " (" + where + ")";
    }

    // Takes `volume`, the package `where` opened under the name `host`: this
    // title's downloadable content when it is not listed already, or its
    // title update's package.
    void AddPackage(const std::shared_ptr<ReadVolume>& volume, const std::string& host, const std::string& where,
                    const std::string& error, Packages& packages)
    {
        if (!volume)
        {
            // A package that a copy spoiled is the player's to copy again;
            // any other file in the folder is only passed over.
            const bool spoiled = error.compare(0, 10, "is damaged") == 0 || error.compare(0, 13, "is incomplete") == 0;
            LOGW("content: %s %s; it is not used%s", where.c_str(), error.c_str(),
                 spoiled ? ". Copy it again from your console." : "");
            packages.refused.push_back(host + " " + error);
            return;
        }
        const ReadVolume::Package& header = volume->Header();
        // Everything the title would be told of it, once, for a log somebody
        // shares: what the package says it is, before what is made of it.
        LOGI("content: %s: title %08X, content type %08X, version %08X, licence bits %08X, %zu files at its root",
             Described(*volume, where).c_str(), header.titleId, header.contentType, header.version, header.licenceBits,
             volume->RootFiles().size());
        if (header.titleId != T_TITLE_ID)
        {
            LOGW("content: %s is for another game (title %08X), not this one (%08X); it is not used",
                 Described(*volume, where).c_str(), header.titleId, unsigned(T_TITLE_ID));
            packages.refused.push_back(host + " is for another game");
            return;
        }
        if (header.contentType == kTitleUpdate)
        {
            LOGI("content: %s is a title update, whose files are for the executable it makes; this is the disc's",
                 where.c_str());
            return;
        }
        if (header.contentType != kMarketplaceContent)
        {
            LOGW("content: %s is neither downloadable content nor a title update (content type %08X); it is not used",
                 Described(*volume, where).c_str(), header.contentType);
            packages.refused.push_back(host + " is neither downloadable content nor a title update");
            return;
        }
        bool renamed = false;
        const std::string name = packages.names.Take(host, &renamed);
        if (name.empty()) return;      // the file of that name, found again
        if (renamed)
            LOGI("content: %s is listed to the title as %s: its name is longer than the %zu characters the title keeps"
                 " and another package's begins the same", Described(*volume, where).c_str(), name.c_str(),
                 content::kNameMax);
        packages.content.push_back({ name, volume });
    }

    // Every package of this title's downloadable content under `folder`, which
    // may be the console's own tree (Content\0000000000000000\<title>\00000002)
    // copied whole, or the packages alone; and its title update's package.
    void FindDownloaded(const fs::path& folder, Packages& packages)
    {
        constexpr int kDeepest = 6;
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(folder, fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        {
            if (it.depth() >= kDeepest) it.disable_recursion_pending();
            std::error_code entryError;
            if (!it->is_regular_file(entryError)) continue;
            std::string error;
            const auto volume = ReadVolume::OpenPackage(it->path(), error);
            AddPackage(volume, it->path().filename().string(), it->path().string(), error, packages);
        }
    }

    // The packages a disc image holds where a console's hard disk has them
    // after the disc's install (content/0000000000000000/<title>/00000002/):
    // Advanced Warfare's install disc, read where it lies with nothing copied
    // out. `image` is named as the disc image is (volume.h).
    void FindInImage(const std::string& image, Packages& found)
    {
        std::string error;
        const auto listing = install::Source::Open(install::FromUtf8(image), error);
        if (!listing)
        {
            LOGW("content: the install disc's image %s: %s; its content is not used", image.c_str(), error.c_str());
            return;
        }
        char folder[64];
        std::snprintf(folder, sizeof folder, "content/0000000000000000/%08x/00000002/", unsigned(T_TITLE_ID));
        const size_t length = std::strlen(folder);
        // By name, as a folder of them is listed: the order the image's own
        // tree gives them is not the order the title has met them in.
        std::vector<const install::Source::File*> packages;
        for (const auto& file : listing->DeepFiles())
        {
            std::string lower = file.name;
            for (char& c : lower) c = char(std::tolower(uint8_t(c)));
            if (lower.size() > length && lower.compare(0, length, folder) == 0 &&
                lower.find('/', length) == std::string::npos)
                packages.push_back(&file);
        }
        std::sort(packages.begin(), packages.end(), [](const auto* a, const auto* b) { return a->name < b->name; });
        for (const auto* file : packages)
        {
            const auto volume = ReadVolume::OpenPackage(image, file->offset, file->size, error);
            AddPackage(volume, file->name.substr(length), image + ":" + file->name, error, found);
        }
    }

    // Looked for once, when the title first asks: MW2_DLC_DIR, the `dlc`
    // folder beside the game folder, the one beside the disc image, and the
    // install disc's image (MW2_INSTALL_DISC_IMAGE). Copies in a folder come
    // first: a player who has them need not have the image in. `gameRoot` is
    // for the one that asks before the kernel is told the game folder
    // (ReadTitleUpdateFile).
    Packages& InstalledPackages(const fs::path* gameRoot = nullptr)
    {
        static Packages packages = [gameRoot]
        {
            Packages found;
            // One folder or several, with semicolons between: the install
            // disc's packages and the player's packs need not be in one.
            if (const char* named = env::Text("MW2_DLC_DIR"))
            {
                const std::string folders = named;
                for (size_t at = 0; at <= folders.size();)
                {
                    const size_t end = std::min(folders.find(';', at), folders.size());
                    if (end > at) FindDownloaded(fs::path(folders.substr(at, end - at)), found);
                    at = end + 1;
                }
            }
            FindDownloaded(fs::absolute(gameRoot ? *gameRoot : GameRoot()).parent_path() / "dlc", found);
            if (const auto& disc = Disc(); disc && !disc->Path().empty())
                FindDownloaded(fs::absolute(disc->Path()).parent_path() / "dlc", found);
            if (const char* image = env::Text("MW2_INSTALL_DISC_IMAGE")) FindInImage(image, found);
            return found;
        }();
        return packages;
    }

    const std::vector<Downloaded>& DownloadedContent() { return InstalledPackages().content; }

    // What the title is given of them: a package it lists and mounts, the
    // packages whose files are found on its drive as well, and the marker it
    // is answered there when that is not the package's own.
    struct Listed
    {
        const Downloaded* package = nullptr;
        std::vector<std::shared_ptr<ReadVolume>> joined;
        std::string marker, markerIs;
        // Which of its packs the title takes the drive for: the marker's
        // number, 0 where this file does not read markers.
        uint32_t pack = 0;
    };

// Modern Warfare 3 itself: Call of Duty 4, Advanced Warfare and Black Ops III
// are built with MW3_TITLE as well, and take their packages as they are
// (Black Ops III's are told by dlccompat<n>.id and dlc0zm.id: with this
// rule none of them was used and the multiplayer asked for its content).
    const std::vector<Listed>& ListedContent()
    {
        static const std::vector<Listed> listed = []
        {
            std::vector<Listed> all;
            for (const Downloaded& package : DownloadedContent()) all.push_back({ &package });
            return all;
        }();
        return listed;
    }

    void ContentMounted() {}
}

uint32_t kernel::ListDownloadedContent(uint32_t buffer, uint32_t bufferSize, size_t& next)
{
    const auto& content = ListedContent();
    uint32_t written = 0;
    for (; next < content.size() && (written + 1) * kContentDataSize <= bufferSize; next++, written++)
    {
        const uint32_t at = buffer + written * kContentDataSize;
        std::memset(GuestPtr<uint8_t>(at), 0, kContentDataSize);
        *GuestPtr<be32>(at + kContentDeviceId) = kSaveDeviceId;
        *GuestPtr<be32>(at + kContentType) = kMarketplaceContent;
        const Downloaded& package = *content[next].package;
        const std::u16string& display = package.volume->Header().displayName;
        auto* wide = GuestPtr<be16>(at + kContentDisplayName);
        for (size_t i = 0; i < display.size() && i + 1 < kContentDisplayMax; i++) wide[i] = uint16_t(display[i]);
        std::memcpy(GuestPtr<char>(at + kContentFileName), package.name.data(), package.name.size());
    }
    return written;
}

std::vector<std::shared_ptr<ReadVolume>> kernel::DownloadedContentVolumes()
{
    std::vector<std::shared_ptr<ReadVolume>> volumes;
    for (const Downloaded& package : DownloadedContent()) volumes.push_back(package.volume);
    return volumes;
}

std::vector<kernel::ContentFile> kernel::DownloadedContentFiles()
{
    std::vector<ContentFile> files;
    const auto add = [&files](const ReadVolume& volume, uint32_t pack)
    {
        // The console's names are of its own alphabet; anything else in one is left out.
        std::string package;
        for (const char16_t c : volume.Header().displayName)
            if (c >= 0x20 && c < 0x7F) package += char(c);
        for (const std::string& name : volume.RootFiles()) files.push_back({ name, package, pack });
    };
    for (const Listed& listed : ListedContent())
    {
        add(*listed.package->volume, listed.pack);
        for (const auto& joined : listed.joined) add(*joined, listed.pack);
    }
    return files;
}

const fs::path& kernel::SaveRoot()
{
    // Beside the runtime, not inside the game root: the game root is the disc.
#ifdef MW2_PS5
    // A title is started in no folder to rely on; its own is /app0.
    static const fs::path root = fs::path("/app0/saves");
#else
    static const fs::path root = fs::path("saves");
#endif
    return root;
}

// Memcard_InitializeSystem. The table is clear when it returns, so this is the
// moment to answer the question the prompt would ask.

// Which storage devices exist. The title asks before it offers to save, and a
// "no" here is the save-device prompt.
PPC_FUNC(__imp__XamContentGetDeviceState)
{
    const uint32_t deviceId = ctx.r3.u32;
    const uint32_t result = (deviceId == kSaveDeviceId) ? X_ERROR_SUCCESS
                                                        : X_ERROR_DEVICE_NOT_CONNECTED;
    CompleteOverlapped(ctx.r4.u32, result);
    ctx.r3.u64 = result;
}

// XDEVICE_DATA { id, type, totalBytes, freeBytes, friendlyName[28] }. The title
// compares the free space with the size it is about to write and refuses to
// save if it does not fit, so the numbers have to be real enough to pass.
PPC_FUNC(__imp__XamContentGetDeviceData)
{
    const uint32_t deviceId = ctx.r3.u32;
    if (deviceId != kSaveDeviceId) { ctx.r3.u64 = X_ERROR_DEVICE_NOT_CONNECTED; return; }

    if (auto* data = GuestPtr<be32>(ctx.r4.u32))
    {
        constexpr uint64_t kTotal = 16ull * 1024 * 1024 * 1024;
        constexpr uint64_t kFree  =  8ull * 1024 * 1024 * 1024;
        std::memset(data, 0, 80);
        data[0] = kSaveDeviceId;
        data[1] = 1;                                   // XCONTENTDEVICETYPE_HDD
        *GuestPtr<be64>(ctx.r4.u32 + 8)  = kTotal;
        *GuestPtr<be64>(ctx.r4.u32 + 16) = kFree;
        auto* name = GuestPtr<be16>(ctx.r4.u32 + 24);  // 28 wide characters
        const char* friendly = "Hard Drive";
        for (int i = 0; friendly[i] && i < 27; i++) name[i] = uint16_t(friendly[i]);
    }
    ctx.r3.u64 = X_ERROR_SUCCESS;
}

// Mount a package as a drive. The disposition in the low nibble of the flags
// says whether it may be created, and the caller is told which of the two
// happened so it knows whether there is a save in there to read.
PPC_FUNC(__imp__XamContentCreateEx)
{
    kernel::NoteLastError(ctx, "XamContentCreateEx");
    const uint32_t rootName    = ctx.r4.u32;
    const uint32_t contentData = ctx.r5.u32;
    const uint32_t flags       = ctx.r6.u32;
    const uint32_t dispositionOut = ctx.r7.u32;
    const uint32_t licenseOut  = ctx.r8.u32;
    const uint32_t overlapped  = kernel::StackArgument(ctx, 8);

    const std::string drive = GuestString(rootName, 32);
    const std::string file  = SafeName(GuestString(contentData + kContentFileName, kContentFileMax));
    if (drive.empty() || file.empty() || !contentData)
    {
        CompleteOverlapped(overlapped, X_ERROR_INVALID_PARAMETER);
        ctx.r3.u64 = X_ERROR_INVALID_PARAMETER;
        return;
    }

    const uint32_t type = *GuestPtr<be32>(contentData + kContentType);
    const uint32_t device = *GuestPtr<be32>(contentData + kContentDeviceId);
    if (type == kMarketplaceContent)
    {
        // A map pack: one of the packages listed, as a drive of its files.
        // The licence it reports is the package's own, every bit its header
        // grants: the console would match them against the profile and the
        // console the package was bought on, and neither is here.
        const Listed* listed = nullptr;
        for (const Listed& one : ListedContent())
            if (one.package->name == file) listed = &one;
        const std::shared_ptr<ReadVolume> volume = listed ? listed->package->volume : nullptr;
        const uint32_t result = volume ? X_ERROR_SUCCESS : X_ERROR_PATH_NOT_FOUND;
        if (volume)
        {
            MountContent(drive, volume, listed->joined, listed->marker, listed->markerIs);
            LOGK("content: mounted %s: on %s (downloadable content, read-only)", drive.c_str(), volume->Name().c_str());
            if (!listed->joined.empty())
                LOGK("content: %s: has the files of %zu more packages", drive.c_str(), listed->joined.size());
            if (!listed->marker.empty())
                LOGK("content: %s:\\%s is the package's %s", drive.c_str(), listed->marker.c_str(), listed->markerIs.c_str());
            ContentMounted();
        }
        else LOGK("content: there is no downloadable content named %s (%s: asked to open it)", file.c_str(), drive.c_str());
        if (auto* d = GuestPtr<be32>(dispositionOut)) *d = 2u;      // XCONTENT_EXISTING
        uint32_t licence = volume ? volume->Header().licenceBits : 0u;
        if (auto* l = GuestPtr<be32>(licenseOut)) *l = licence;
        CompleteOverlapped(overlapped, result);
        ctx.r3.u64 = result;
        return;
    }
    const fs::path package = SaveRoot() / file;
    std::error_code ec;
#ifdef T_SAVE_FILE_NAME
    // A save the title cannot read back is put right before it is mounted:
    // a package that is not there but has a whole backup is the backup, for a
    // title that opens it to read, and a broken one makes way for the backup
    // whatever the title means to do with it.
    if (file == T_SAVE_FILE_NAME)
        MendSave(package, (flags & 0xF) == kOpenExisting || (flags & 0xF) == kOpenAlways);
#endif
    const bool existed = fs::is_directory(package, ec);

    // "Create always" and "truncate" both mean the package the title gets is a
    // new empty one. Keeping the old contents instead is not a smaller version
    // of that: the title saves by creating its file with CREATE_NEW, so a
    // leftover file from the last save collides and the save fails.
    const uint32_t disposition = flags & 0xF;
    const bool clear = disposition == kCreateAlways || disposition == kTruncate;

    uint32_t result = X_ERROR_SUCCESS;
    switch (disposition)
    {
    case kCreateNew:    if (existed) result = X_ERROR_ALREADY_EXISTS; break;
    case kOpenExisting:
    case kTruncate:     if (!existed) result = X_ERROR_PATH_NOT_FOUND; break;
    case kCreateAlways:
    case kOpenAlways:
    default:            break;
    }
    if (!result && clear && existed) RotatePackage(package);
    if (!result && !fs::create_directories(package, ec) && !fs::is_directory(package, ec))
        result = X_ERROR_PATH_NOT_FOUND;

    if (!result)
    {
        MountDevice(drive, package);
        LOGK("content: mounted %s: on %s (device %u, type %u, %s)", drive.c_str(),
             package.string().c_str(), device, type,
             !existed ? "new" : clear ? "emptied" : "existing");
        if (!existed) safe_area::NewSave(file);
    }
    // Asked to open a package nobody has saved yet: the first look for a new
    // player's stats, or for a save before the first.
    else if (result == X_ERROR_PATH_NOT_FOUND && !existed)
        LOGK("content: there is no %s yet (%s: asked to open it)", package.string().c_str(), drive.c_str());
    else
    {
        LOGK("content: refused %s: on %s -- error %u", drive.c_str(),
             package.string().c_str(), result);
    }

    // XCONTENT_NEW / XCONTENT_EXISTING, and a licence mask of nothing, which is
    // what a package made on this console rather than bought carries.
    if (auto* d = GuestPtr<be32>(dispositionOut)) *d = existed ? 2u : 1u;
    if (auto* l = GuestPtr<be32>(licenseOut)) *l = 0;
    CompleteOverlapped(overlapped, result);
    ctx.r3.u64 = result;
}

PPC_FUNC(__imp__XamContentClose)
{
    kernel::NoteLastError(ctx, "XamContentClose");
    const std::string drive = GuestString(ctx.r3.u32, 32);
    if (!drive.empty())
    {
        UnmountDevice(drive);
        LOGK("content: closed %s:", drive.c_str());
    }
    CompleteOverlapped(ctx.r4.u32, X_ERROR_SUCCESS);
    ctx.r3.u64 = X_ERROR_SUCCESS;
}

PPC_FUNC(__imp__XamContentDelete)
{
    const uint32_t contentData = ctx.r4.u32;
    const std::string file = SafeName(GuestString(contentData + kContentFileName, kContentFileMax));
    uint32_t result = X_ERROR_FILE_NOT_FOUND;
    if (!file.empty())
    {
        std::error_code ec;
        const fs::path package = SaveRoot() / file;
        const bool there = fs::is_directory(package, ec);
        if (there)
        {
            fs::remove_all(package, ec);
            result = ec ? X_ERROR_PATH_NOT_FOUND : X_ERROR_SUCCESS;
        }
        // The player asked for this save to be gone, so the copies
        // RotatePackage and MendSave kept go with it -- leaving one would be
        // a save that is still on disk after being deleted, and for a title
        // MendSave knows one that comes back as the package when it is not
        // there.
        if (!there || !result)
        {
            std::error_code also;
            for (const char* kept : { ".bak", ".bad" })
            {
                fs::path copy = package;
                copy += kept;
                fs::remove_all(copy, also);
            }
            if (there) LOGK("content: deleted %s", package.string().c_str());
        }
    }
    CompleteOverlapped(ctx.r5.u32, result);
    ctx.r3.u64 = result;
}
