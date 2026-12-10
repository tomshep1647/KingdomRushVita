"""mkaac.py SRC_ROOT OUT_ROOT REL...: Ogg Vorbis music -> KVAA (24-byte header + ADTS AAC-LC 160 kb/s) for the Vita's
hardware decoder (src/kv/kv_aac.c), written as OUT_ROOT/REL (same .ogg name; klove recognises it by content).
The header keeps the exact sample count and the encoder delay so loops stay gapless. Uses ffmpeg (host tool).
Output is game data: build/ only."""
import os, struct, subprocess, sys

PRIMING = 1024   # ffmpeg's native AAC encoder delay (measured on MusicMainMenu.ogg, 2026-12-09)

src, out = sys.argv[1], sys.argv[2]
for rel in sys.argv[3:]:
    p = os.path.join(src, rel)
    info = subprocess.run(['ffprobe', '-v', 'error', '-select_streams', 'a:0', '-show_entries', 'stream=sample_rate,channels',
                           '-of', 'csv=p=0', p], capture_output=True, text=True, check=True).stdout.strip().split(',')
    rate, ch = int(info[0]), int(info[1])
    pcm = subprocess.run(['ffmpeg', '-v', 'error', '-i', p, '-f', 's16le', '-'], capture_output=True, check=True).stdout
    frames = len(pcm) // (2 * ch)
    aac = subprocess.run(['ffmpeg', '-v', 'error', '-f', 's16le', '-ar', str(rate), '-ac', str(ch), '-i', '-',
                          '-c:a', 'aac', '-b:a', '160k' if ch == 2 else '96k', '-f', 'adts', '-'],
                         input=pcm, capture_output=True, check=True).stdout
    dst = os.path.join(out, rel)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    with open(dst, 'wb') as f:
        f.write(b'KVAA' + struct.pack('<5I', 1, frames, PRIMING, rate, ch) + aac)
    print(f'{rel}: {frames / rate:.1f} s, {ch} ch, ogg {os.path.getsize(p) // 1024} KB -> aac {len(aac) // 1024} KB')
