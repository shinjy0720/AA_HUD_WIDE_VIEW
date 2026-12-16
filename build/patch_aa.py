#!/usr/bin/env python3
"""The AA copy's own changes to Wide View's 2.0 sources (after build-aa.sh renamed every CarPlay path).

    python3 build/patch_aa.py <copied src dir>

Each change names its anchor; when Wide View or 2.0 change the code, the build stops here.
"""
import os
import sys

SRC = sys.argv[1]


def edit(name, pairs):
    p = os.path.join(SRC, name)
    s = open(p, encoding='utf-8').read()
    for old, new, why in pairs:
        n = s.count(old)
        if n != 1:
            raise SystemExit('patch_aa.py: %s: %s: anchor found %d times (Wide View / 2.0 changed): %r' % (name, why, n, old[:80]))
        s = s.replace(old, new)
    open(p, 'w', encoding='utf-8').write(s)


# ---- cpm.cpp: the menu plugin "AA HUD 고급설정" -------------------------------------------------------------------------------------
edit('cpm.cpp', [
    ('1, "CarPlay Advanced Settings", "CarPlay Advanced", 1, (void *)AaHudMenu_create',
     '1, "AA HUD Advanced Settings", "MINI Custom App Installer", 1, (void *)AaHudMenu_create',
     'the plugin\'s name'),
    # never shadow a system binary: mm-ipod (CarPlay's route guidance) and Connectivity (the knob / touchpad) are CarPlay's install's
    ('bool shadowOn(const Shadow &s) {\n',
     'bool shadowOn(const Shadow &s) {\n  if (s.sys)  // AA HUD 고급설정: nothing is shadowed (nbt-aad draws; mm-ipod and Connectivity are CarPlay\'s)\n    return true;\n',
     'shadowOn'),
    ('void shadowOff(const Shadow &s) {\n',
     'void shadowOff(const Shadow &s) {\n  if (s.sys)  // AA HUD 고급설정: nothing was shadowed\n    return;\n',
     'shadowOff'),
    # always the HUD-only menu (the turn-by-turn install's mode): the rows that patch the HMI are hidden, the switches are files
    ('  kHudOnly = flagGet(kHudOnlyMark);\n',
     '  kHudOnly = true;  // AA HUD 고급설정: always the HUD-only menu (nothing of the HMI or Connectivity is patched)\n',
     'HUD-only'),
])

# ---- rgchs.c: the clusterhud client for one Android Auto session -------------------------------------------------------------------
edit('rgchs.c', [
    ('  rgc_c = chs_open("carplay", CHS_ABI);', '  rgc_c = chs_open("androidauto", CHS_ABI);', 'the client\'s app id'),
    ('    snprintf(b, sizeof b, "chs: worker started in mm-ipod pid %d", getpid());',
     '    snprintf(b, sizeof b, "chs: worker started in nbt-aad pid %d (Android Auto session)", getpid());', 'the start line'),
    ('             rgc_stop ? "mm-ipod is ending normally" : "the service did not answer", rgc_g_sent, rgc_g_bad);',
     '             rgc_stop ? "the Android Auto session ended" : "the service did not answer", rgc_g_sent, rgc_g_bad);', 'the end line'),
    ('"chs: CarPlay directions through the clusterhud service: CarPlay draws, the service delivers. Look: fill %d, blink %d, effect "',
     '"chs: Android Auto directions through the clusterhud service: we draw, the service delivers. Look: fill %d, blink %d, effect "',
     'the look line'),
    # nbt-aad outlives a session (phone out, AA stopped): the worker ends with the session and starts again with the next (aaw_shim.c)
    ('void rgc_kick(void) {', '''/* AA HUD Wide View: the Android Auto session ended (aaw_shim.c SSL_free): the worker takes its pictures back and ends (as at mm-ipod's
   end), and the next session's first message starts a new one (rgc_kick). */
void rgc_session_end(void) {
  unsigned k;
  if (!rgc_started)
    return;
  if (!rgc_done) {
    rgc_stop = 1;
    for (k = 0; k < 80 && !rgc_done; k++) /* the drawings removed, INACTIVE sent, the session closed: about 600 ms */
      usleep(15000);
  }
  if (rgc_done) {
    rgc_stop = 0;
    rgc_done = 0;
    __atomic_store_n(&rgc_started, 0, __ATOMIC_RELEASE);
  }
}

void rgc_kick(void) {''', 'session end'),
])

# ---- rgwide.cpp: what Android Auto does not send ----------------------------------------------------------------------------------
edit('rgwide.cpp', [
    # AA gives the step after this one without a distance: the next row shows its arrow and road only
    ('    wv::fmtDist(w.next_step, v.nNum, sizeof v.nNum, &v.nUnit);\n',
     '    if (w.next_step)\n      wv::fmtDist(w.next_step, v.nNum, sizeof v.nNum, &v.nUnit);\n    else\n      v.nNum[0] = 0, v.nUnit = "";  // AA: no step length\n',
     'next row without a distance'),
    # the hold of a re-inserted maneuver shows the next one at its step length: none from AA
    ('    if (holdNext(*g, g_w)) {', '    if (g_w.next_step && holdNext(*g, g_w)) {  // AA: no step length, no hold', 'hold'),
    ('"wide view: USB %s asked by the menu: usb20.sh started (pid %d)"', '"wide view: USB %s asked: started from nbt-aad (pid %d)"',
     'the USB line'),
])
print('patch_aa.py: cpm.cpp, rgchs.c, rgwide.cpp')
