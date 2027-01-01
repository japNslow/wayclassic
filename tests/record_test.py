"""Integration with the SDL playback server, a synthetic fb0 and real FFmpeg."""
from array import array
import json
import math
import os
from pathlib import Path
import socket
import struct
import subprocess as sp
import tempfile
import time


def wait_for(predicate):
    for _ in range(500):
        if predicate():
            return
        time.sleep(.01)
    raise AssertionError("timed out waiting for recorder")


def verify(path, w, h, fps, channels, codec):
    video, audio = json.loads(sp.check_output([
        "ffprobe", "-v", "error", "-show_streams", "-of", "json", path]))["streams"]
    assert (video["width"], video["height"], video["codec_name"]) == (w, h, codec)
    assert video["r_frame_rate"] == f"{fps}/1"
    assert audio["codec_name"] == "aac" and audio["channels"] == channels
    assert abs(float(video["duration"]) - float(audio["duration"])) < .05
    decode = ["ffmpeg", "-v", "error", "-i", path]
    pixels = sp.check_output(decode + ["-vf", "scale=1:1", "-pix_fmt", "rgb24", "-f", "rawvideo", "-"])
    assert pixels[0] > 220 and max(pixels[-3:]) < 10
    pcm = array("h", sp.check_output(decode + ["-ac", "1", "-f", "s16le", "-"]))
    assert max(pcm[:4400]) < 50 and max(pcm[9000:23000]) > 5000 and max(pcm[-4400:]) < 50
    print(path.name, w, h, codec, fps, "fps, AAC channels", channels, video["duration"], audio["duration"])


with tempfile.TemporaryDirectory() as tmp:
    run = Path(tmp) / "images/test/run"
    run.mkdir(parents=True)
    env = dict(os.environ, WAYCLASSIC_HOME=tmp, SDL_AUDIODRIVER="dummy")
    audio = sp.Popen(["build/wayclassic-audio", run / "audio.sock"], env=env)
    try:
        wait_for((run / "audio.sock").exists)
        for api, w, h, fps, channels, codec in [(10,480,800,15,1,"mpeg4"), (19,720,1280,24,2,"h264")]:
            fb = run / "fb0"
            fb.write_bytes(struct.pack("<4s7I", b"WCFB",1,w,h,w*4,1,1,0) + b"\xff\0\0\xff" * w*h)
            dest = run.parent / "shared/Movies/ScreenRecorder"
            before = set(dest.glob("*.mp4"))
            rec = sp.Popen(["python3", "display/wayclassic_record.py", run, dest, str(api)], stdin=sp.PIPE)
            try:
                wait_for((run / "fb0.rec").exists)
                cli = ["target/release/wayclassic", "record", "test"]
                sp.run(cli + ["start"], env=env, check=True)
                wait_for((run / "fb0.active").exists)
                time.sleep(.2)
                with socket.socket(socket.AF_UNIX) as s:
                    s.connect(str(run / "audio.sock"))
                    s.sendall(struct.pack("<III", 44100, 2, 16))
                    s.sendall(b"".join(struct.pack("<h", int(12000*math.sin(i*.1)))*2 for i in range(17640)))
                time.sleep(.5)
                with fb.open("r+b") as f:
                    f.seek(28)
                    f.write(b"\1")
                time.sleep(.35)
                if api == 10:
                    sp.run(cli + ["stop"], env=env, check=True)
                    wait_for(lambda: not (run / "fb0.active").exists())
                rec.stdin.close()
                assert rec.wait(timeout=10) == 0
                assert not (run / "fb0.active").exists() and not list(dest.glob("*.part"))
                path, = set(dest.glob("*.mp4")) - before
                verify(path, w, h, fps, channels, codec)
            finally:
                rec.kill()
                rec.wait()
    finally:
        audio.kill()
        audio.wait()
