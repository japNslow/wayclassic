"""Record guest RGBA and time-aligned internal PCM. stdin EOF means VM shutdown."""
from datetime import datetime
import mmap
import os
from pathlib import Path
import select
import socket
import struct
import subprocess
import sys
import time

RATE = 44100


def clock():
    return time.monotonic_ns() * RATE // 1_000_000_000


class Mixer:
    """Stereo s16le at 44.1 kHz, indexed in sample frames on CLOCK_MONOTONIC."""
    def __init__(self, start):
        self.cursor = start
        self.pending = bytearray()
        self.ends = {}

    def add(self, packet):
        if len(packet) <= 16 or len(packet) % 4:
            return
        stamp, stream = struct.unpack_from("=QQ", packet)
        # Keep contiguous writes sample-exact despite SDL's block-size jitter.
        previous = self.ends.get(stream, stamp)
        if abs(previous - stamp) < RATE // 25:
            stamp = previous
        if stamp > self.cursor + RATE:
            return
        data = packet[16:]
        self.ends[stream] = stamp + len(data) // 4
        offset = (stamp - self.cursor) * 4
        if offset < 0:
            data, offset = data[-offset:], 0
        if not data:
            return
        buf = self.pending
        if offset >= len(buf):
            buf.extend(bytes(offset - len(buf)))
            buf.extend(data)
            return
        # Simultaneous guest streams. Saturate instead of wrapping loud samples.
        overlap = min(len(buf) - offset, len(data))
        with memoryview(buf)[offset:offset+overlap].cast("h") as dst:
            for i, sample in enumerate(memoryview(data)[:overlap].cast("h")):
                dst[i] = min(32767, max(-32768, dst[i] + sample))
        buf.extend(data[overlap:])

    def take(self, frames):
        size = frames * 4
        data = self.pending[:size]
        del self.pending[:size]
        self.cursor += frames
        self.ends = {k: v for k, v in self.ends.items() if v >= self.cursor}
        return data.ljust(size, b"\0")


def capture(proc, audio, control, tap, fb, fps, marker, frame_size):
    # Both pipes are nonblocking so a busy encoder cannot stall input or PCM reception.
    video = proc.stdin.fileno()
    os.set_blocking(video, False)
    os.set_blocking(audio, False)
    start = clock()
    mix = Mixer(start)
    marker.touch()
    black = bytes(frame_size)
    frames = 0
    end = None
    quit_vm = False
    pending = {video: memoryview(b""), audio: memoryview(b"")}
    while True:
        now = clock()
        if proc.poll() is not None:
            raise OSError("FFmpeg exited early")
        if end is not None and now - end > RATE * 10:
            raise OSError("FFmpeg did not drain")
        if not pending[video] and start + frames * RATE // fps < (end or now):
            pending[video] = memoryview(black if fb[28] & 1 else fb[32:32+frame_size])
            frames += 1
        # Allow late audio packets one small block of scheduling slack.
        until = end or (now - RATE // 20)
        if not pending[audio] and until > mix.cursor:
            pending[audio] = memoryview(mix.take(min(4096, until - mix.cursor)))
        writing = [fd for fd, data in pending.items() if data]
        if end and not writing:
            return quit_vm
        ready, writable, _ = select.select([] if end else [0, control, tap], writing, [], .01)
        if tap in ready:
            mix.add(tap.recv(8192))
        if 0 in ready or (control in ready and control.recv(32) in (b"toggle", b"stop")):
            quit_vm = 0 in ready
            count = max(1, ((clock() - start) * fps + RATE - 1) // RATE)
            end = start + count * RATE // fps
        for fd in writable:
            pending[fd] = pending[fd][os.write(fd, pending[fd]):]


def record(run, dest, legacy, control, tap, fb):
    magic, version, w, h, stride, fmt = struct.unpack_from("<4s5I", fb)
    if (magic, version, stride, fmt) != (b"WCFB", 1, w*4, 1) or len(fb) < 32 + stride*h:
        raise ValueError("invalid fb0")
    fps = 15 if legacy else 24
    codec = (["-c:v", "mpeg4", "-b:v", "1100k"] if legacy else
             ["-c:v", "libx264", "-profile:v", "baseline", "-preset", "veryfast",
              "-b:v", "3000k", "-maxrate", "4000k", "-bufsize", "6000k"])
    dest.mkdir(parents=True, exist_ok=True)
    path = dest / datetime.now().strftime("ScreenRecord_%Y%m%d_%H%M%S_%f.mp4")
    tmp = path.with_suffix(".part")
    marker = run / "fb0.active"
    read_fd, write_fd = os.pipe()
    with os.fdopen(read_fd, "rb") as reader, os.fdopen(write_fd, "wb") as writer:
        cmd = ["ffmpeg", "-nostdin", "-loglevel", "error", "-n",
               "-f", "rawvideo", "-pixel_format", "rgba",
               "-video_size", f"{w}x{h}", "-framerate", str(fps), "-i", "pipe:0",
               "-f", "s16le", "-ar", str(RATE), "-ac", "2",
               "-probesize", "32", "-analyzeduration", "1", "-i", f"pipe:{read_fd}",
               *codec, "-threads:v", "2", "-pix_fmt", "yuv420p", "-g", str(fps*2),
               "-c:a", "aac", "-ac", "1" if legacy else "2", "-b:a", "64k" if legacy else "96k",
               "-movflags", "+faststart", "-f", "mp4", str(tmp)]
        proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, pass_fds=(read_fd,))
        reader.close()
        try:
            print(f"wayclassic: REC {path}", flush=True)
            quit_vm = capture(proc, write_fd, control, tap, fb, fps, marker, stride*h)
            writer.close()
            proc.stdin.close()
            if proc.wait(timeout=30):
                raise OSError("FFmpeg encoding failed")
            tmp.rename(path)
            print(f"wayclassic: saved {path}", flush=True)
            return quit_vm
        finally:
            marker.unlink(missing_ok=True)
            if proc.poll() is None:
                proc.kill()
            proc.wait()
            proc.stdin.close()
            tmp.unlink(missing_ok=True)


def main(run, dest, api):
    os.umask(0o077)
    ctl_path, tap_path = run / "fb0.rec", run / "audio.sock.rec"
    for path in (ctl_path, tap_path, run / "fb0.active"):
        path.unlink(missing_ok=True)
    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as control:
        control.bind(str(ctl_path))
        try:
            while True:
                ready = select.select([0, control], [], [])[0]
                if 0 in ready:
                    break
                if control.recv(32) not in (b"toggle", b"start"):
                    continue
                try:
                    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as tap, (run / "fb0").open("rb") as f:
                        tap.bind(str(tap_path))
                        with mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as fb:
                            if record(run, dest, api <= 13, control, tap, fb):
                                break
                except (OSError, ValueError, struct.error, subprocess.TimeoutExpired) as exc:
                    print(f"wayclassic: recording failed: {exc}", file=sys.stderr)
                finally:
                    tap_path.unlink(missing_ok=True)
        finally:
            ctl_path.unlink(missing_ok=True)


if __name__ == "__main__":
    main(Path(sys.argv[1]), Path(sys.argv[2]), int(sys.argv[3]))
