#!/usr/bin/env python3
"""AA HUD Wide View end to end on the PC: aa/aaw_shim.c (SSL_read with Android Auto channel-10 / 12 messages in), the AA copy of Wide
View's clusterhud client (rgchs.c, rgchsdraw.cpp, rgwide.cpp as build-aa.sh renamed and patch_aa.py changed them) and clusterhud's
client library, against clusterhud's own host service with its null back end in the MINI F5x HUD family. The service's log shows what
would go to the HUD: Wide View's picture as show_bitmap in the HUD's MAP area (d=1 a=2), 248 x 116.

    AAWORK=<build-aa.sh's work dir (KEEP_WORK=1)> CLUSTERHUD_SRC=<clusterhud checkout> python3 tests/test_e2e_aa.py
"""
import os
import re
import shutil
import socket
import struct
import subprocess
import tempfile
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
WORK = Path(os.environ.get('AAWORK', '/tmp/aaout/work')).resolve()
SRC = WORK / 'src'
CHS = Path(os.environ.get('CLUSTERHUD_SRC', '/tmp/wv20/work20/clusterhud')).resolve()
CFLAGS = ['-std=gnu99', '-w', '-DCHS_HOST', '-DRGHOOK_CHS', '-I', str(SRC), '-I', str(CHS / 'include'), '-I', str(CHS / 'src/proto'),
          '-I', str(CHS / 'src/port')]

# the "real" OpenSSL of the test: SSL_read returns the frame the test queued ("aa <hex>"); "free" ends the session
HARNESS = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
typedef struct ssl_st SSL;
int SSL_read(SSL *, void *, int);
void SSL_free(SSL *);
static unsigned char q[8192];
static int qn;
int aaw_test_real_read(SSL *s, void *buf, int num) { (void)s; int n = qn < num ? qn : num; memcpy(buf, q, (size_t)n); qn = 0; return n; }
static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c - 'a' + 10; }
int main(void) {
  char line[16384];
  SSL *ssl = (SSL *)0x1234;
  while (fgets(line, sizeof line, stdin)) {
    if (!strncmp(line, "sleep ", 6)) usleep((unsigned)strtol(line + 6, 0, 10) * 1000);
    else if (!strncmp(line, "exit", 4)) { printf("ok\n"); fflush(stdout); exit(0); }
    else if (!strncmp(line, "free", 4)) SSL_free(ssl);
    else if (!strncmp(line, "aa ", 3)) {
      qn = 0;
      for (const char *h = line + 3; h[0] > ' ' && h[1] > ' ' && qn < (int)sizeof q; h += 2) q[qn++] = (unsigned char)(hexv(h[0]) << 4 | hexv(h[1]));
      unsigned char buf[8192];
      SSL_read(ssl, buf, sizeof buf);
    }
    printf("ok\n"); fflush(stdout);
  }
  return 0;
}
'''


# ---- protobuf, as Android Auto sends it ---------------------------------------------------------------------------------------------
def varint(v):
    out = b''
    while True:
        b = v & 0x7f
        v >>= 7
        out += bytes([b | (0x80 if v else 0)])
        if not v:
            return out


def fv(f, v):
    return varint(f << 3) + varint(v)


def fs(f, b):
    if isinstance(b, str):
        b = b.encode()
    return varint(f << 3 | 2) + varint(len(b)) + b


def step(mtype, road, lanes=(), exit_number=0, exit_angle=0):
    man = fv(1, mtype) + (fv(2, exit_number) if exit_number else b'') + (fv(3, exit_angle) if exit_angle else b'')
    body = fs(1, man) + fs(2, fs(1, road))
    for dirs in lanes:
        body += fs(3, b''.join(fs(1, fv(1, sh) + fv(2, 1 if hl else 0)) for sh, hl in dirs))
    return body


def state(*steps):
    return struct.pack('>H', 0x8006) + b''.join(fs(1, s) for s in steps)


def status(v):
    return struct.pack('>H', 0x8003) + fv(1, v)


def position(metres, shown, unit, road='', rem=None, eta=None):
    dist = fv(1, metres) + fs(2, shown) + fv(3, unit)
    body = fs(1, fs(1, dist))
    if rem or eta:
        dd = (fs(1, fs(2, rem[0]) + fv(3, rem[1])) if rem else b'') + (fs(2, eta) if eta else b'')
        body += fs(2, dd)
    if road:
        body += fs(3, fs(1, road))
    return struct.pack('>H', 0x8007) + body


def song(title, artist):
    return struct.pack('>H', 0x8003) + fs(1, title) + fs(2, artist)


SHOW = re.compile(r'show_bitmap d=1 a=2 x=(-?\d+) y=(-?\d+) w=(\d+) h=(\d+)')


class AaWideView(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='aaw-e2e-')
        d = Path(cls.tmp.name)
        out = d / 'svc-out'
        subprocess.run(['make', '-C', str(CHS), 'OUT=%s' % out, '%s/clusterhud-svc' % out], check=True, capture_output=True)
        cls.svc = out / 'clusterhud-svc'
        objs = []
        for f in sorted((CHS / 'src/client').glob('*.c')) + [CHS / 'src/maneuver/maneuver.c']:
            o = d / (f.stem + '.o')
            subprocess.run(['clang'] + CFLAGS + ['-c', '-o', str(o), str(f)], check=True)
            objs.append(str(o))
        subprocess.run(['clang'] + CFLAGS + ['-c', '-o', str(d / 'rgchs.o'), str(SRC / 'rgchs.c')], check=True)
        for f in ('rgchsdraw.cpp', 'rgwide.cpp'):
            subprocess.run(['clang++', '-std=c++11', '-w', '-fno-exceptions', '-fno-rtti', '-DRGHOOK_CHS', '-DWV_SIM_NO', '-DWV_SONG_ALWAYS',
                            '-I', str(SRC),
                            '-I', str(CHS / 'include'), '-c', '-o', str(d / (f + '.o')), str(SRC / f)], check=True)
        subprocess.run(['clang', '-std=gnu99', '-w', '-DAAW_HOST', '-DRGHOOK_CHS', '-I', str(HERE / 'aa'), '-I', str(SRC), '-c', '-o',
                        str(d / 'shim.o'), str(HERE / 'aa/aaw_shim.c')], check=True)
        (d / 'h.c').write_text(HARNESS)
        subprocess.run(['clang', '-w', '-c', '-o', str(d / 'h.o'), str(d / 'h.c')], check=True)
        subprocess.run(['clang++', '-o', str(d / 'h'), str(d / 'h.o'), str(d / 'shim.o'), str(d / 'rgchs.o'), str(d / 'rgchsdraw.cpp.o'),
                        str(d / 'rgwide.cpp.o')] + objs + ['-lpthread', '-ldl'], check=True)
        cls.exe = d / 'h'

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix='aaw-'))
        self.addCleanup(shutil.rmtree, self.dir, True)
        self.shm = self.dir / 'shm'
        self.home = self.dir / 'home'
        self.shm.mkdir()
        self.home.mkdir()
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.bind(('127.0.0.1', 0))
        self.port = s.getsockname()[1]
        s.close()
        self.env = dict(os.environ, CHS_PORT=str(self.port), CHS_SHM_DIR=str(self.shm), CLUSTERHUD_HOME=str(self.home),
                        RGHOOK_LOG=str(self.dir / 'rghook.log'), RGHOOK_CFG=str(self.dir), CHS_NULL_FAMILY='mini-f5x-hud')
        for f in ('/dev/shmem/aahud-wvstart',):
            try:
                os.unlink(f)
            except OSError:
                pass
        self.log = self.shm / 'clusterhud-null.log'
        self.procs = []
        self.addCleanup(self.stop_all)
        p = subprocess.Popen([str(self.svc)], env=self.env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.procs.append(p)
        for _ in range(100):
            if (self.shm / 'clusterhud-state').exists():
                break
            time.sleep(0.05)
        else:
            self.fail('service did not start')
        self.client = subprocess.Popen([str(self.exe)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, env=self.env)
        self.procs.append(self.client)

    def stop_all(self):
        for p in self.procs:
            if p.poll() is None:
                p.kill()
            p.wait()
            for f in (p.stdin, p.stdout):
                if f:
                    f.close()

    def send(self, *lines):
        for l in lines:
            self.client.stdin.write(l + '\n')
            self.client.stdin.flush()
            self.assertEqual(self.client.stdout.readline().strip(), 'ok')

    def aa(self, frame):
        self.send('aa ' + frame.hex())

    def rglog(self):
        f = self.dir / 'rghook.log'
        return f.read_text() if f.exists() else ''

    def wait(self, pred, what, timeout=10.0):
        t = time.time() + timeout
        while time.time() < t:
            text = self.log.read_text() if self.log.exists() else ''
            if pred(text, self.rglog()):
                return text
            time.sleep(0.1)
        self.fail('%s: not seen\nnull log:\n%s\nrghook.log:\n%s' % (what, self.log.read_text() if self.log.exists() else '(none)',
                                                                    self.rglog()))

    def test_session_start_shows_the_no_route_picture(self):
        self.aa(song('Love wins all', 'IU'))  # any first message of the session starts Wide View's client
        self.wait(lambda n, r: SHOW.search(n) and 'no route' in r, 'the no-route picture')
        self.assertIn('worker started in nbt-aad', self.rglog())

    def test_route_picture_from_android_auto(self):
        self.aa(status(1))
        self.aa(state(step(8, '호수로', lanes=[[(1, 0)], [(1, 1)], [(3, 1)]]), step(7, '서부간선로')))
        self.aa(position(320, '320', 1, road='중앙로', rem=('4.3', 2), eta='오후 5:54'))
        text = self.wait(lambda n, r: SHOW.search(n) and re.search(r'wide view: picture \d+ \(route', r), 'the route picture')
        x, y, w, h = (int(v) for v in SHOW.findall(text)[-1])
        self.assertEqual((w, h), (248, 116))
        self.assertNotIn('picture 1 (route, green', self.rglog())

    def test_song_always_in_the_empty_row(self):
        # beta.37 (the user 12/18): Android Auto gives no next turn, so the row under the divider shows the song playing now all the
        # time (here the session's first song, which never gets the 5 s "new song" row)
        self.aa(song('Love wins all', 'IU'))
        self.aa(status(1))
        self.aa(state(step(8, '호수로')))
        self.aa(position(320, '320', 1, road='중앙로', rem=('4.3', 2), eta='오후 5:54'))
        self.wait(lambda n, r: re.search(r'wide view: picture \d+ \(route[^)]*, song', r), 'the route picture with the song row')

    def test_session_end_takes_the_picture_down_and_the_next_session_starts_again(self):
        self.aa(status(1))
        self.aa(state(step(8, '호수로')))
        self.aa(position(320, '320', 1))
        self.wait(lambda n, r: SHOW.search(n), 'the picture')
        self.send('free')  # phone out: SSL_free of the session's SSL
        self.wait(lambda n, r: 'worker ends' in r, 'the worker ends with the session')
        text = self.wait(lambda n, r: 'clear d=1 a=2' in n.split('show_bitmap')[-1], 'the picture taken back (clear d=1 a=2)')
        if os.environ.get('AAW_SHOW_LOGS'):
            print(text[-1500:], self.rglog()[-1500:])
        n0 = len(re.findall(r'worker started', self.rglog()))
        self.aa(song('Next', 'Artist'))  # a new session's first message
        self.wait(lambda n, r: len(re.findall(r'worker started', r)) == n0 + 1, 'a new worker for the next session')
        # 1.0.18: and its picture (nbt-aad lives on between sessions, mm-ipod does not: the HUD was never claimed again after the first)
        shown = len(SHOW.findall(self.log.read_text()))
        self.wait(lambda n, r: len(SHOW.findall(n)) > shown or SHOW.search(n.split('clear d=1 a=2')[-1]), 'the second session\'s picture')
        self.assertEqual(self.rglog().count('HUD MAP claimed: 0'), 2)
        self.assertNotIn('8 times in a row', self.rglog())

    def test_route_capture_writes_each_message(self):
        # 1.0.20 (the user 12/23): switch route_capture: each navigation message into the log with its texts, a repeat left out
        (self.dir / 'route_capture').write_text('1')
        self.aa(status(1))
        cue = fs(4, fs(1, '과속카메라 60 300m'))
        self.aa(struct.pack('>H', 0x8006) + fs(1, step(8, '호수로') + cue))
        self.aa(position(320, '320', 1, road='중앙로'))
        self.aa(position(320, '320', 1, road='중앙로'))  # the same again: left out
        self.wait(lambda n, r: r.count('AACAP 8007') == 1 and 'AACAP 8006' in r, 'the captured messages')
        self.assertIn('"과속카메라 60 300m"', self.rglog())
        self.assertIn('"호수로"', self.rglog())
        self.assertEqual(self.rglog().count('AACAP 8007'), 1)

    def test_no_capture_without_the_switch(self):
        self.aa(status(1))
        self.aa(state(step(8, '호수로')))
        self.aa(position(320, '320', 1))
        self.wait(lambda n, r: SHOW.search(n), 'the picture')
        self.assertNotIn('AACAP', self.rglog())


if __name__ == '__main__':
    unittest.main()
