// hyprctl for hyprmac: the same command line as Hyprland's hyprctl, talking to
// the same socket path, so scripts and keybinds that call hyprctl keep working.
//   hyprctl [-j] [-i N] [--batch "cmd1 ; cmd2"] COMMAND [ARGS...]
#include <algorithm>
#include <cerrno>
#include <csignal>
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

static int pidOf(const fs::path& dir) {
    std::ifstream lock(dir / "hyprland.lock");
    int pid = 0;
    lock >> pid;
    return pid;
}

static std::vector<fs::path> instances() {
    std::vector<fs::path> v;
    std::error_code       ec;
    for (auto& e : fs::directory_iterator(runtimeDir() + "/hypr", ec))
        if (e.is_directory() && fs::exists(e.path() / ".socket.sock")) v.push_back(e.path());
    std::erase_if(v, [](auto& d) { const int pid = pidOf(d); return pid <= 0 || (kill(pid, 0) != 0 && errno == ESRCH); }); // left behind by a crash
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return fs::last_write_time(a) < fs::last_write_time(b); }); // oldest first, as Hyprland numbers them
    return v;
}

static int request(const fs::path& dir, const std::string& req, bool quiet, std::string* into = nullptr) {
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
    if (into) { *into = reply; return 0; }
    if (!quiet) {
        std::fwrite(reply.data(), 1, reply.size(), stdout);
        if (!reply.empty() && reply.back() != '\n') std::fputc('\n', stdout);
    }
    return reply.starts_with("Invalid") || reply.starts_with("unknown request") ? 1 : 0;
}

int main(int argc, char** argv) {
    std::string flags, batch;
    bool        quiet = false, follow = false;
    int         inst  = -1;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "-j" || a == "--json") flags += "j";
        else if (a == "-r" || a == "--refresh") flags += "r";
        else if (a == "-a" || a == "--all") flags += "a";
        else if (a == "-q" || a == "--quiet") quiet = true;
        else if (a == "-f" || a == "--follow") follow = true;
        else if ((a == "-i" || a == "--instance") && i + 1 < argc) inst = std::atoi(argv[++i]);
        else if (a == "--batch" && i + 1 < argc) batch = argv[++i];
        else if (a == "-h" || a == "--help") {
            std::puts("usage: hyprctl [-j] [-i N] [--batch \"cmd ; cmd\"] COMMAND [ARGS]\n"
                      "commands: activewindow activeworkspace animations binds clients configerrors cursorpos decorations descriptions\n"
                      "          devices dismissnotify dispatch eval getoption getprop globalshortcuts instances keyword kill layers\n"
                      "          layouts locked monitors notify plugin reload repl rollinglog [-f] setcursor seterror setprop splash\n"
                      "          status submap switchxkblayout systeminfo version workspacerules workspaces\n"
                      "hyprmac:  settings   mac brightness|lock|media   animtest [ax|live|snapshot] [N]   animstats");
            return 0;
        } else args.push_back(a);
    }
    if (!args.empty() && args[0] == "instances") {
        const bool json = flags.find('j') != std::string::npos;
        std::string out;
        for (auto& d : instances()) {
            struct stat st{};
            stat((d / "hyprland.lock").c_str(), &st);
            const std::string id = d.filename().string(), time = std::to_string((long long)st.st_mtime), pid = std::to_string(pidOf(d));
            if (json) out += (out.empty() ? "\n{\n    \"instance\": \"" : ",\n{\n    \"instance\": \"") + id + "\",\n    \"time\": " + time + ",\n    \"pid\": " + pid + ",\n    \"wl_socket\": \"\"\n}";
            else out += "instance " + id + ":\n\ttime: " + time + "\n\tpid: " + pid + "\n\twl socket: none\n\n";
        }
        std::fputs((json ? "[" + out + "\n]\n" : out).c_str(), stdout);
        return 0;
    }
    fs::path dir;
    if (const char* sig = std::getenv("HYPRLAND_INSTANCE_SIGNATURE"); sig && *sig && inst < 0) dir = fs::path(runtimeDir()) / "hypr" / sig;
    else {
        auto all = instances();
        if (all.empty()) { std::fputs("HYPRLAND_INSTANCE_SIGNATURE not set and no hyprmac instance found. Is hyprmac running?\n", stderr); return 2; }
        if (inst >= (int)all.size()) { std::fputs("no such instance\n", stderr); return 1; }
        dir = inst < 0 ? all.back() : all[(size_t)inst];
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
    if (follow && !args.empty() && args[0] == "rollinglog") { // new lines as they come
        for (std::string last;; usleep(300000)) {
            std::string log;
            if (int r = request(dir, req, false, &log)) return r;
            const size_t at = last.empty() ? std::string::npos : log.rfind(last);
            std::fputs(log.c_str() + (at == std::string::npos ? 0 : at + last.size()), stdout);
            std::fflush(stdout);
            const size_t end = log.size() > 1 ? log.rfind('\n', log.size() - 2) : std::string::npos;
            last = log.substr(end == std::string::npos ? 0 : end + 1);
        }
    }
    return request(dir, req, quiet);
}
