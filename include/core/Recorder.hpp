#pragma once
// core::Recorder -- frames in, a video file out, through ffmpeg (M9, s013).
// GTK-free (POSIX only), so the selftest drives it headless with a stand-in
// child (`sh -c 'cat > file'`).
//
//   * The encoder is a separate program, run as a child with its stdin a pipe:
//     Noodle links no codec library and ships no codec. ffmpeg is a RUNTIME
//     need; ./build.sh installs it with the build deps (Fedora: ffmpeg-free,
//     which has VP9 / VP8).
//   * Frames go through a small queue to a writer thread, so a slow encoder
//     never blocks the UI: busy() says "wait before the next one".
//   * WebM wants VP9 (or VP8, or AV1): pick_encoder() takes the best that
//     `ffmpeg -encoders` lists.
//   * The child's errors go to a temp file; finish() hands back the tail of it
//     when the encoder fails.
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <sys/types.h>

namespace noodle::core {

// The program's full path, found on $PATH ("" if it is not there).
std::string find_program(const std::string& name);

// The encoder to use for WebM, from `ffmpeg -hide_banner -encoders` output:
// libvpx-vp9, else libvpx (VP8), else libaom-av1 / libsvtav1; "" = none.
std::string pick_encoder(const std::string& encoders_listing);

struct VideoSpec {
    int         width = 1920, height = 1080;   // made even (the encoders want it)
    int         fps = 30;
    std::string encoder = "libvpx-vp9";
};
// ffmpeg's argv: raw RGBX frames on stdin (bottom row first, as GL reads
// them -- flipped back here), the encoder's quality settings, `out`.
std::vector<std::string> ffmpeg_args(const std::string& ffmpeg, const VideoSpec& v, const std::string& out);

class Recorder {
public:
    Recorder() = default;
    ~Recorder();                                  // cancels if still running
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    // Run argv[0] with its stdin a pipe. False + why if it can't start.
    bool start(const std::vector<std::string>& argv, std::string* error);
    // Queue one frame (moved in). False once the child has stopped taking them.
    bool push(std::vector<unsigned char> frame);
    bool busy() const;                            // the queue is full: wait
    int  written() const;                         // frames the child has taken
    // No more frames: close the pipe, wait for the child. True if it ended
    // well; else `error` says why (the tail of what it printed).
    bool finish(std::string* error);
    // Stop now: kill the child, forget the frames. `out` is the caller's to delete.
    void cancel();
    bool running() const { return m_pid > 0; }

    static constexpr std::size_t kQueue = 6;

private:
    void writer();
    std::string tail() const;

    pid_t                                   m_pid = -1;
    int                                     m_fd = -1;          // the child's stdin
    std::string                             m_log;              // the child's stderr, a temp file
    std::thread                             m_thread;
    mutable std::mutex                      m_mu;
    std::condition_variable                 m_cv;
    std::deque<std::vector<unsigned char>>  m_q;
    bool                                    m_closing = false;
    bool                                    m_broken = false;   // a write failed: the child is gone
    bool                                    m_inflight = false; // the writer holds a frame (out of the queue)
    int                                     m_written = 0;
};

}  // namespace noodle::core
