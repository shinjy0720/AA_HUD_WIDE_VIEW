#!/usr/bin/env python3
"""The AA menu's description and texts from Wide View's 2.0 menu (plugin/CarPlayMenu.xml, CarPlayMenu_ALL_Texts.zip).

    python3 build/menu_aa.py <CarPlayMenu.xml> <AaHudMenu.xml> <CarPlayMenu_ALL_Texts.zip> <AaHudMenu_ALL_Texts.zip>

Kept: Wide View (HUD) > (every row and "경로 없을 때 가운데 화면" with the paints), "차량 및 HUD 종류". Out of the first screen: the rows
that belong to CarPlay's install (CarPlay full screen, Restart CarPlay, Update from USB, Copy logs to USB, Restart to apply, Remove
the plugin).
"""
import io
import os
import re
import sys
import zipfile

src, dst, tsrc, tdst = sys.argv[1:5]
NAME_EN, NAME_KO = 'AA HUD Advanced Settings', 'AA HUD 고급설정'
DROP = {'5', '144', '990', '991', '9', '1600'}  # first screen: full screen, Restart CarPlay, USB update, USB logs, Restart to apply,
# and Wide View 0.2.0-beta.48's "플러그인 삭제" (CarPlay's carplay-advanced.sh uninstall: not the AA install's own; none before beta.48)
OPTIONAL = {'1600', '144'}  # Wide View 0.2.0-beta.63 drops Restart CarPlay itself
AAUSB = bool(os.environ.get('AAUSB'))  # 2026-12-16: "Android Auto USB 업데이트" (MINI_Android_auto tools/aa-usb.sh, build-aa.sh) keeps row 990
if AAUSB:
    DROP.discard('990')

s = open(src, encoding='utf-8').read()
s, n = re.subn(r'(<pluginApp [^>]*?)text="[^"]*"', r'\1text="%s"' % NAME_EN, s, count=1)
assert n == 1, 'pluginApp'
assert 'insertStateID="50" insertAfterFocusID="7514"' in s, 'ConnectedDrive place (Wide View menu20.py)'
m = re.search(r'(<hmiState id="20" )text="[^"]*"(.*?</hmiState>)', s, re.S)
assert m, 'first screen'
body = m.group(2)
for a in DROP:
    body, k = re.subn(r'\n[ \t]*<(?:checkbox|button) action="%s" [^>]*/>' % a, '', body)
    assert k == 1 or (k == 0 and a in OPTIONAL), 'row %s: %d' % (a, k)
body = re.sub(r'(\n[ \t]*<separator id="\d+"/>)+(\n[ \t]*</components>)', r'\2', body)  # no separator at the end
body = re.sub(r'(<components>)(\n[ \t]*<separator id="\d+"/>)+', r'\1', body)  # nor at the start
s = s[:m.start()] + m.group(1) + 'text="%s"' % NAME_EN + body + s[m.end():]
s = s.replace('<?xml version="1.0" encoding="UTF-8"?>', '<?xml version="1.0" encoding="UTF-8"?>\n<!-- AA HUD 고급설정 (AA HUD Wide View): '
              'Wide View 0.2\'s menu of nbtevo-carplay-advanced 2.0 as AaHudMenu (switches in /var/opt/hmi/data/rw/aahudmenu), '
              'build/menu_aa.py. ConnectedDrive menu. -->', 1)
open(dst, 'w', encoding='utf-8').write(s)

# texts: the menu's name in every language file (2.0's menu is Korean in every iDrive language)
zin = zipfile.ZipFile(tsrc)
buf = io.BytesIO()
with zipfile.ZipFile(buf, 'w') as z:
    for nm in zin.namelist():
        data = zin.read(nm)
        if nm.lower().endswith('.txt'):
            lines = data.decode('utf-8').split('\n')
            done = False
            for i, l in enumerate(lines):
                if l.startswith('1='):
                    lines[i] = '1=' + NAME_KO
                    done = True
            if not done:
                lines.insert(1, '1=' + NAME_KO)
            # 1.2.0: row 345 (switch screen_probe) records every Android Auto screen picture the reader takes (aa/aa_screen.c), no restart
            lines = ['345=AA 화면 전체 녹화 (로그용)' if l.startswith('345=') else l for l in lines]
            if AAUSB:
                lines = [l for l in lines if not l.startswith('360=')]
                lines.insert(1, '360=Android Auto USB 업데이트')
            data = '\n'.join(lines).encode('utf-8')
        z.writestr(zipfile.ZipInfo(nm, (2026, 12, 16, 0, 0, 0)), data, zipfile.ZIP_DEFLATED)
open(tdst, 'wb').write(buf.getvalue())
print('menu_aa.py: %s, %s' % (dst, tdst))
