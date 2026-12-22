// hyprctl for hyprmac: the same command line as Hyprland's hyprctl, talking to
// the same socket path, so scripts and keybinds that call hyprctl keep working.
//   hyprctl [-j] [-i N] [--batch "cmd1 ; cmd2"] COMMAND [ARGS...]
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

static std::string runtimeDir() {
    if (const char* x = std::getenv("XDG_RUNTIME_DIR"); x && *x) return x;
    return "/tmp/hypr-runtime-" + std::to_string(getuid());
}

static std::vector<fs::path> instances() {
    std::vector<fs::path> v;
    std::error_code       ec;
    for (auto& e : fs::directory_iterator(runtimeDir() + "/hypr", ec))
        if (e.is_directory() && fs::exists(e.path() / ".socket.sock")) v.push_back(e.path());
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return fs::last_write_time(a) > fs::last_write_time(b); });
    return v;
}

static int request(const fs::path& dir, const std::string& req, bool quiet) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    std::string p = (dir / ".socket.sock").string();
    std::strncpy(a.sun_path, p.c_str(), sizeof(a.sun_path) - 1);
    if (connect(fd, (sockaddr*)&a, sizeof(a)) < 0) {
        std::fprintf(stderr, "Couldn't connect to %s. (3)\n", p.c_str());
        return 3;
    }
    if (write(fd, req.data(), req.size()) != (ssize_t)req.size()) return 4;
    std::string reply;
    char        buf[8192];
    ssize_t     n;
    while ((n = read(fd, buf, sizeof(buf))) > 0) reply.append(buf, n);
    close(fd);
    if (!quiet) {
        std::fwrite(reply.data(), 1, reply.size(), stdout);
        if (!reply.empty() && reply.back() != '\n') std::fputc('\n', stdout);
    }
    return reply.starts_with("Invalid") || reply.starts_with("unknown request") ? 1 : 0;
}

int main(int argc, char** argv) {
    std::string flags, batch;
    bool        quiet = false;
    int         inst  = -1;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "-j" || a == "--json") flags += "j";
        else if (a == "-r" || a == "--refresh") flags += "r";
        else if (a == "-a" || a == "--all") flags += "a";
        else if (a == "-q" || a == "--quiet") quiet = true;
        else if ((a == "-i" || a == "--instance") && i + 1 < argc) inst = std::atoi(argv[++i]);
        else if (a == "--batch" && i + 1 < argc) batch = argv[++i];
        else if (a == "-h" || a == "--help") {
            std::puts("usage: hyprctl [-j] [-i N] [--batch \"cmd ; cmd\"] COMMAND [ARGS]\n"
                      "commands: version clients activewindow workspaces activeworkspace monitors binds dispatch keyword\n"
                      "          reload getoption animations layouts submap configerrors cursorpos notify seterror instances\n"
                      "hyprmac:  settings   animtest [ax|live|snapshot] [N]   animstats");
            return 0;
        } else args.push_back(a);
    }
    if (!args.empty() && args[0] == "instances") {
        for (auto& d : instances()) {
            std::ifstream lock(d / "hyprland.lock");
            std::string   pid;
            std::getline(lock, pid);
            std::printf("instance %s:\n\ttime: 0\n\tpid: %s\n\twl socket: none\n\n", d.filename().c_str(), pid.c_str());
        }
        return 0;
    }
    fs::path dir;
    if (const char* sig = std::getenv("HYPRLAND_INSTANCE_SIGNATURE"); sig && *sig && inst < 0) dir = fs::path(runtimeDir()) / "hypr" / sig;
    else {
        auto all = instances();
        if (all.empty()) { std::fputs("HYPRLAND_INSTANCE_SIGNATURE not set and no hyprmac instance found. Is hyprmac running?\n", stderr); return 2; }
        dir = all[std::clamp(inst < 0 ? 0 : inst, 0, (int)all.size() - 1)];
    }
    std::string req;
    if (!batch.empty()) {
        req = "[[BATCH]]";
        size_t s = 0;
        while (s <= batch.size()) {
            size_t e = batch.find(';', s);
            std::string c = batch.substr(s, e == std::string::npos ? std::string::npos : e - s);
            c.erase(0, c.find_first_not_of(' '));
            if (!c.empty()) req += flags + "/" + c + ";";
            if (e == std::string::npos) break;
            s = e + 1;
        }
    } else {
        if (args.empty()) { std::fputs("usage: hyprctl COMMAND [ARGS] (hyprctl --help)\n", stderr); return 1; }
        req = flags + "/";
        for (size_t i = 0; i < args.size(); ++i) req += (i ? " " : "") + args[i];
    }
    return request(dir, req, quiet);
}
