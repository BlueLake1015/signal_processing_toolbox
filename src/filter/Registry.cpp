#include "Registry.h"

#include "../common/Error.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace fs = std::filesystem;

namespace xvsig {

#if defined(_WIN32)
static const char prefix[] = "xvsig_", suffix[] = ".dll";
#else
static const char prefix[] = "libxvsig_", suffix[] = ".so";
#endif

static const int anchor = 0; // its address tells where this library is

static fs::path ownFolder()
{
#if defined(_WIN32)
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&anchor), &module);
    wchar_t path[32768];
    const DWORD length = GetModuleFileNameW(module, path, 32768);
    return fs::path(std::wstring(path, length)).parent_path();
#else
    Dl_info info{};
    if (!dladdr(&anchor, &info) || !info.dli_fname)
        return {};
    std::error_code error;
    const fs::path path = fs::canonical(info.dli_fname, error);
    return error ? fs::path() : path.parent_path();
#endif
}

static const XvSigPlugin *loadPlugin(const fs::path &file)
{
    XvSigPluginEntry entry = nullptr;
#if defined(_WIN32)
    // DLLs that belong to a plugin can be next to it. A missing one must not open a message box.
    DWORD mode = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &mode);
    const DWORD flags = file.is_absolute() ? LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS : 0;
    HMODULE module = LoadLibraryExW(file.c_str(), nullptr, flags);
    SetThreadErrorMode(mode, nullptr);
    if (module)
        entry = reinterpret_cast<XvSigPluginEntry>(reinterpret_cast<void *>(GetProcAddress(module, XVSIG_PLUGIN_ENTRY)));
#else
    if (void *module = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL))
        entry = reinterpret_cast<XvSigPluginEntry>(dlsym(module, XVSIG_PLUGIN_ENTRY));
    else if (std::getenv("XVSIG_DEBUG"))
        std::fprintf(stderr, "XvSignal: %s\n", dlerror());
#endif
    // Plugins stay loaded: libraries may have threads or thread local data
    const XvSigPlugin *plugin = entry ? entry() : nullptr;
    return plugin && plugin->abi == XVSIG_PLUGIN_ABI && plugin->struct_size >= sizeof(XvSigPlugin) ? plugin : nullptr;
}

namespace {

class Registry {
public:
    static Registry &instance()
    {
        static Registry *registry = new Registry; // never destroyed, as the plugins
        return *registry;
    }

    std::recursive_mutex mutex;
    std::vector<Library> libraries;

    void addFolder(const fs::path &folder)
    {
        std::error_code error;
        m_folders.push_back(folder);
        std::vector<fs::path> files;
        for (const auto &entry : fs::directory_iterator(folder, error)) {
            const std::string name = entry.path().filename().string();
            if (name.rfind(prefix, 0) == 0 && entry.path().extension() == suffix)
                files.push_back(entry.path());
        }
        std::sort(files.begin(), files.end());
        for (const fs::path &file : files) {
            const std::string stem = file.stem().string();
            m_files.emplace(stem.substr(std::strlen(prefix)), file);
        }
    }

    std::string data(const std::string &name) const
    {
        std::error_code error;
        for (const fs::path &folder : m_folders) {
            if (fs::exists(folder / fs::u8path(name), error))
                return (folder / fs::u8path(name)).string();
        }
        return {};
    }

    void load(const std::string &name) // empty: all
    {
        for (auto it = m_files.begin(); it != m_files.end();) {
            if (!name.empty() && it->first != name) {
                ++it;
                continue;
            }
            const fs::path file = it->second;
            it = m_files.erase(it);
            add(loadPlugin(file));
        }
    }

private:
    Registry()
    {
        for (const XvSigPlugin *plugin : builtinPlugins())
            add(plugin);
        if (const char *folders = std::getenv("XVSIG_PLUGINS")) {
#if defined(_WIN32)
            const char separator = ';';
#else
            const char separator = ':';
#endif
            const std::string list = folders;
            for (size_t from = 0; from <= list.size();) {
                const size_t to = std::min(list.find(separator, from), list.size());
                if (to > from)
                    addFolder(fs::u8path(list.substr(from, to - from)));
                from = to + 1;
            }
        }
        const fs::path own = ownFolder();
        if (!own.empty())
            addFolder(own / "xvsignal");
#if defined(__ANDROID__) && defined(XVSIG_PLUGIN_NAMES)
        // In an app all libraries are in one place, perhaps still inside the APK, that cannot be listed
        for (const char *name : {XVSIG_PLUGIN_NAMES})
            m_files.emplace(name, std::string(prefix) + name + suffix);
#endif
    }

    void add(const XvSigPlugin *plugin)
    {
        if (!plugin || (plugin->available && !plugin->available()))
            return;
        for (const Library &library : libraries) {
            if (!std::strcmp(library.plugin->name, plugin->name))
                return;
        }
        libraries.push_back({plugin, isGpl(plugin->license)});
    }

    std::vector<fs::path> m_folders;
    std::map<std::string, fs::path> m_files; // found, but not loaded yet
};

} // namespace

bool isGpl(const char *license)
{
    const std::string text = license;
    for (size_t at = text.find("GPL"); at != std::string::npos; at = text.find("GPL", at + 3)) {
        if (at == 0 || text[at - 1] != 'L')
            return true;
    }
    return false;
}

std::vector<Match> findOperation(int kind, const std::string &operation, const std::string &name)
{
    Registry &registry = Registry::instance();
    std::lock_guard<std::recursive_mutex> lock(registry.mutex);
    const bool automatic = name.empty() || name == "auto";
    registry.load(automatic ? std::string() : name);
    std::vector<Match> matches;
    for (const Library &library : registry.libraries) {
        if (automatic ? library.gpl : name != library.plugin->name)
            continue;
        for (int32_t i = 0; i < library.plugin->operation_count; ++i) {
            const XvSigOperation &o = library.plugin->operations[i];
            if (o.kind == kind && operation == o.name && (o.rank > 0 || !automatic))
                matches.push_back({library.plugin, &o});
        }
    }
    std::stable_sort(matches.begin(), matches.end(), [](const Match &a, const Match &b) { return a.operation->rank > b.operation->rank; });
    return matches;
}

std::string findData(const std::string &name)
{
    Registry &registry = Registry::instance();
    std::lock_guard<std::recursive_mutex> lock(registry.mutex);
    return registry.data(name);
}

const std::vector<Library> &allLibraries()
{
    Registry &registry = Registry::instance();
    std::lock_guard<std::recursive_mutex> lock(registry.mutex);
    registry.load({});
    return registry.libraries;
}

std::vector<std::string> parameterNames(const XvSigOperation &operation)
{
    std::vector<std::string> names;
    const std::string text = operation.params ? operation.params : "";
    for (size_t from = 0; from < text.size();) {
        const size_t end = std::min(text.find('\n', from), text.size());
        names.push_back(text.substr(from, std::min(text.find('=', from), end) - from));
        from = end + 1;
    }
    return names;
}

} // namespace xvsig

using namespace xvsig;

XvSigResult xvSigAddPluginFolder(const char *folder)
{
    if (!folder)
        return fail(XVSIG_ERR_INVALID, "folder is NULL");
    return guarded([&] {
        std::error_code error;
        const fs::path path = fs::absolute(fs::u8path(folder), error);
        if (!fs::is_directory(path, error))
            return fail(XVSIG_ERR_INVALID, "%s is not a folder", folder);
        Registry &registry = Registry::instance();
        std::lock_guard<std::recursive_mutex> lock(registry.mutex);
        registry.addFolder(path);
        return XVSIG_OK;
    });
}

int32_t xvSigLibraryCount(void)
{
    return int32_t(allLibraries().size());
}

XvSigResult xvSigLibraryGet(int32_t index, XvSigLibrary *library)
{
    const std::vector<Library> &all = allLibraries();
    if (!library || index < 0 || size_t(index) >= all.size())
        return fail(XVSIG_ERR_INVALID, "there is no library %d", int(index));
    static thread_local std::string operations;
    const XvSigPlugin &p = *all[size_t(index)].plugin;
    operations.clear();
    for (int32_t i = 0; i < p.operation_count; ++i) {
        const std::string name = p.operations[i].name;
        if (("," + operations + ",").find("," + name + ",") == std::string::npos)
            operations += (operations.empty() ? "" : ",") + name;
    }
    *library = {p.name, p.version, p.license, p.description, operations.c_str(), all[size_t(index)].gpl};
    return XVSIG_OK;
}

const char *xvSigLibrariesFor(const char *kind, const char *operation)
{
    static thread_local std::string names;
    names.clear();
    if (!kind || !operation)
        return "";
    const std::string k = kind, o = operation;
    const int number = o == "fft" ? XVSIG_KIND_FFT : k == "video" ? XVSIG_KIND_VIDEO : k == "audio" ? XVSIG_KIND_AUDIO : o == "decode" ? XVSIG_KIND_DECODE : XVSIG_KIND_ENCODE;
    for (const Match &m : findOperation(number, o, {}))
        names += (names.empty() ? "" : ",") + std::string(m.plugin->name);
    for (const Library &library : allLibraries()) {
        for (int32_t i = 0; library.gpl && i < library.plugin->operation_count; ++i) {
            if (library.plugin->operations[i].kind == number && o == library.plugin->operations[i].name)
                names += (names.empty() ? "" : ",") + std::string(library.plugin->name);
        }
    }
    return names.c_str();
}

const char *xvSigCatalog(void)
{
    static thread_local std::string text;
    static const char *const kinds[] = {"", "video", "audio", "image", "image", "audio"};
    text.clear();
    for (const Library &library : allLibraries()) {
        const XvSigPlugin &p = *library.plugin;
        text += std::string(p.name) + " " + p.version + " (" + p.license + ") - " + p.description + "\n";
        for (int32_t i = 0; i < p.operation_count; ++i) {
            const XvSigOperation &o = p.operations[i];
            text += std::string("  ") + kinds[o.kind] + " " + o.name + "\n";
            const std::string params = o.params ? o.params : "";
            for (size_t from = 0; from < params.size();) {
                const size_t end = std::min(params.find('\n', from), params.size());
                text += "      " + params.substr(from, end - from) + "\n";
                from = end + 1;
            }
        }
    }
    return text.c_str();
}
