#include "core/Recorder.hpp"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace noodle::core {

std::string find_program(const std::string& name) {
    if (name.empty()) return {};
    const auto runnable = [](const std::string& p) {
        struct stat st {};
        return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode) && ::access(p.c_str(), X_OK) == 0;
    };
    if (name.find('/') != std::string::npos) return runnable(name) ? name : std::string();
    const char* path = std::getenv("PATH");
    std::stringstream ss(path ? path : "/usr/local/bin:/usr/bin:/bin");
    std::string dir;
    while (std::getline(ss, dir, ':')) {
        if (dir.empty()) continue;
        const std::string p = dir + "/" + name;
        if (runnable(p)) return p;
    }
    return {};
}

std::string pick_encoder(const std::string& listing) {
    // A row looks like " V....D libvpx-vp9   libvpx VP9 (codec vp9)": the
    // second word is the encoder's name.
    std::stringstream ss(listing);
    std::string line;
    std::vector<std::string> have;
    while (std::getline(ss, line)) {
        std::stringstream ls(line);
        std::string flags, name;
        if (!(ls >> flags >> name)) continue;
        if (flags.empty() || flags[0] != 'V') continue;
        have.push_back(name);
    }
    for (const char* want : {"libvpx-vp9", "libvpx", "libaom-av1", "libsvtav1"})
        if (std::find(have.begin(), have.end(), want) != have.end()) return want;
    return {};
}

std::vector<std::string> ffmpeg_args(const std::string& ffmpeg, const VideoSpec& v, const std::string& out) {
    const int w = std::max(2, v.width & ~1), h = std::max(2, v.height & ~1);
    std::vector<std::string> a = {ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin", "-y",
                                  "-f", "rawvideo", "-pixel_format", "rgb0",
                                  "-video_size", std::to_string(w) + "x" + std::to_string(h),
                                  "-framerate", std::to_string(std::max(1, v.fps)),
                                  "-i", "pipe:0", "-vf", "vflip", "-an", "-c:v", v.encoder};
    // Constant quality: good-looking, a few MB for half a minute at 1080p.
    if (v.encoder == "libvpx-vp9")
        a.insert(a.end(), {"-b:v", "0", "-crf", "31", "-deadline", "good", "-cpu-used", "4", "-row-mt", "1"});
    else if (v.encoder == "libvpx")
        a.insert(a.end(), {"-b:v", "6M", "-crf", "10", "-deadline", "good", "-cpu-used", "4"});
    else if (v.encoder == "libaom-av1")
        a.insert(a.end(), {"-b:v", "0", "-crf", "32", "-cpu-used", "6", "-row-mt", "1"});
    else if (v.encoder == "libsvtav1")
        a.insert(a.end(), {"-crf", "35", "-preset", "8"});
    a.insert(a.end(), {"-pix_fmt", "yuv420p", "-f", "webm", out});
    return a;
}

Recorder::~Recorder() { cancel(); }

bool Recorder::start(const std::vector<std::string>& argv, std::string* error) {
    const auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    if (m_pid > 0) return fail("already recording");
    if (argv.empty()) return fail("nothing to run");
    // A child that dies mid-write must not take Noodle with it: writes to a
    // closed pipe fail with EPIPE instead of raising SIGPIPE.
    struct sigaction sa {};
    if (::sigaction(SIGPIPE, nullptr, &sa) == 0 && sa.sa_handler == SIG_DFL) std::signal(SIGPIPE, SIG_IGN);

    int fds[2];
    if (::pipe2(fds, O_CLOEXEC) != 0) return fail(std::string("pipe: ") + std::strerror(errno));
    char tmpl[] = "/tmp/noodle-ffmpeg-XXXXXX";
    const int logfd = ::mkstemp(tmpl);
    m_log = logfd >= 0 ? tmpl : "";

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fds[0], 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    if (logfd >= 0) posix_spawn_file_actions_adddup2(&fa, logfd, 2);
    std::vector<char*> av;
    for (const auto& s : argv) av.push_back(const_cast<char*>(s.c_str()));
    av.push_back(nullptr);
    pid_t pid = -1;
    const int rc = ::posix_spawn(&pid, av[0], &fa, nullptr, av.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    ::close(fds[0]);
    if (logfd >= 0) ::close(logfd);
    if (rc != 0) {
        ::close(fds[1]);
        return fail("can't run " + argv[0] + ": " + std::strerror(rc));
    }
    m_pid = pid;
    m_fd = fds[1];
    m_closing = m_broken = m_inflight = false;
    m_written = 0;
    m_q.clear();
    m_thread = std::thread([this] { writer(); });
    return true;
}

void Recorder::writer() {
    for (;;) {
        std::vector<unsigned char> f;
        {
            std::unique_lock lk(m_mu);
            m_cv.wait(lk, [&] { return !m_q.empty() || m_closing; });
            if (m_q.empty()) break;   // closing, and nothing left
            // Out of the queue before the write: cancel() may clear the
            // queue meanwhile, and this frame must not be popped twice.
            f = std::move(m_q.front());
            m_q.pop_front();
            m_inflight = true;
        }
        bool ok = true;
        for (std::size_t off = 0; off < f.size();) {
            const ssize_t n = ::write(m_fd, f.data() + off, f.size() - off);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { ok = false; break; }
            off += std::size_t(n);
        }
        std::lock_guard lk(m_mu);
        m_inflight = false;
        if (!ok) { m_broken = true; m_q.clear(); m_cv.notify_all(); break; }
        ++m_written;
        m_cv.notify_all();
    }
}

bool Recorder::push(std::vector<unsigned char> frame) {
    std::unique_lock lk(m_mu);
    if (m_pid <= 0 || m_broken || m_closing) return false;
    // Never more than kQueue waiting: a caller that ignores busy() waits here.
    m_cv.wait(lk, [&] { return m_q.size() + (m_inflight ? 1 : 0) < kQueue || m_broken; });
    if (m_broken) return false;
    m_q.push_back(std::move(frame));
    m_cv.notify_all();
    return true;
}

bool Recorder::busy() const {
    std::lock_guard lk(m_mu);
    return m_q.size() + (m_inflight ? 1 : 0) >= kQueue;
}

int Recorder::written() const {
    std::lock_guard lk(m_mu);
    return m_written;
}

std::string Recorder::tail() const {
    if (m_log.empty()) return {};
    std::ifstream in(m_log);
    std::stringstream ss;
    ss << in.rdbuf();
    std::string s = ss.str();
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    if (s.size() > 400) s = "…" + s.substr(s.size() - 400);
    return s;
}

bool Recorder::finish(std::string* error) {
    if (m_pid <= 0) {
        if (error) *error = "not recording";
        return false;
    }
    {
        std::lock_guard lk(m_mu);
        m_closing = true;
        m_cv.notify_all();
    }
    if (m_thread.joinable()) m_thread.join();
    ::close(m_fd);
    m_fd = -1;
    int status = 0;
    while (::waitpid(m_pid, &status, 0) < 0 && errno == EINTR) {}
    m_pid = -1;
    const bool ok = !m_broken && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    if (!ok && error) {
        std::string why = tail();
        if (why.empty())
            why = WIFEXITED(status) ? "the encoder stopped (exit " + std::to_string(WEXITSTATUS(status)) + ")"
                                    : std::string("the encoder was stopped");
        *error = why;
    }
    if (!m_log.empty()) { ::unlink(m_log.c_str()); m_log.clear(); }
    return ok;
}

void Recorder::cancel() {
    if (m_pid <= 0) return;
    ::kill(m_pid, SIGKILL);
    {
        std::lock_guard lk(m_mu);
        m_closing = true;
        m_q.clear();
        m_cv.notify_all();
    }
    // The writer may be mid-write into a pipe nobody reads: closing our end
    // after the child is killed makes that write fail, and it exits.
    int status = 0;
    while (::waitpid(m_pid, &status, 0) < 0 && errno == EINTR) {}
    if (m_thread.joinable()) m_thread.join();
    if (m_fd >= 0) { ::close(m_fd); m_fd = -1; }
    m_pid = -1;
    if (!m_log.empty()) { ::unlink(m_log.c_str()); m_log.clear(); }
}

}  // namespace noodle::core
