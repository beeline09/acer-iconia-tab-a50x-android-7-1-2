#!/usr/bin/env python3
"""Проприетарные файлы picasso: список выводится из make-файлов вендора.

  blobs.py list    --repo <репо>                         путь в вендоре <TAB> путь(и) на планшете <TAB> необязательный
  blobs.py check   --aosp <корень-AOSP> [--repo <репо>]  всё ли на месте (код выхода 1, если нет обязательного)
  blobs.py extract --aosp <корень-AOSP> [--serial S]     adb pull с планшета, затем проверка
  blobs.py md5     --aosp <корень-AOSP>                  md5 имеющихся файлов

Отдельного списка файлов нет — единственный источник это make-файлы:
  vendor/acer/picasso/picasso-vendor.mk        PRODUCT_PACKAGES: устанавливаются только эти модули
  vendor/acer/picasso/proprietary/Android.mk   предсобранные модули (путь на планшете = куда их ставит сборка)
  device/*/*/*.mk                              PRODUCT_COPY_FILES с путями внутри vendor/acer/picasso/proprietary

Файл необязателен, если в make-файле он стоит внутри условия вида
  ifneq (,$(wildcard <путь к файлу>)
— тогда прошивка собирается и без него (например, датчики, которых нет в старых прошивках).

Файлы лежат в <корень-AOSP>/vendor/acer/picasso/proprietary/, в репо только make-файлы."""
import argparse
import glob
import hashlib
import os
import re
import subprocess
import sys

VENDOR = 'vendor/acer/picasso'
PROP = VENDOR + '/proprietary'
OPTIONAL_IF = re.compile(r'^\s*if(n)?eq\b[^#]*\$\(wildcard\b')
IF = re.compile(r'^\s*(ifeq|ifneq|ifdef|ifndef)\b')
ENDIF = re.compile(r'^\s*endif\b')

def logical_lines(text):
    """Строки make-файла с склеенными переносами."""
    buf = ''
    for line in text.splitlines():
        if buf:
            buf = buf + ' ' + line.lstrip()
        else:
            buf = line
        if buf.rstrip().endswith('\\'):
            buf = buf.rstrip()[:-1]
            continue
        yield buf
        buf = ''
    if buf.strip():
        yield buf

def track(line, stack):
    """Стек открытых условий; элемент True, если условие вида «файл может отсутствовать»."""
    if IF.match(line):
        return stack + [bool(OPTIONAL_IF.match(line))]
    if ENDIF.match(line):
        return stack[:-1]
    return stack

def read_makefile_var(block, name):
    """Значение переменной из блока Android.mk (учитывает переносы строк)."""
    m = re.search(r'^' + re.escape(name) + r'\s*:?=\s*(.*?)(?=\n\S|\Z)', block, re.S | re.M)
    return ' '.join(m.group(1).replace('\\\n', ' ').split()) if m else None

def modules(android_mk):
    """Предсобранные модули: (имя, исходник в proprietary/, путь на планшете)."""
    out = []
    for block in re.split(r'^include \$\(CLEAR_VARS\)\s*$', android_mk, flags=re.M)[1:]:
        if not re.search(r'^include \$\(BUILD_PREBUILT\)\s*$', block, re.M):
            continue
        get = lambda n: read_makefile_var(block, n)
        name, src, cls, path, suffix = get('LOCAL_MODULE'), get('LOCAL_SRC_FILES'), get('LOCAL_MODULE_CLASS'), get('LOCAL_MODULE_PATH'), get('LOCAL_MODULE_SUFFIX')
        if not name or not src or src.startswith('/') or '$' in src:
            continue
        # во что сборка превращает модуль (build/core/prebuilt.mk + base_rules.mk)
        if cls == 'SHARED_LIBRARIES' and path in ('$(TARGET_OUT)/lib', '$(TARGET_OUT)/lib/hw', '$(TARGET_OUT)/lib/egl'):
            dest = path[len('$(TARGET_OUT)/'):] + '/' + name + (suffix or '')
        elif cls == 'EXECUTABLES' and path in ('$(TARGET_OUT_EXECUTABLES)', '$(TARGET_OUT)/bin'):
            dest = 'bin/' + name + (suffix or '')
        elif cls == 'ETC' and path == '$(TARGET_OUT_ETC)/firmware':
            dest = 'etc/firmware/' + name + (suffix or '')
        else:
            sys.exit('tools/blobs.py: неизвестная схема установки модуля %s (class=%s path=%s suffix=%s) — добавьте её в modules()' % (name, cls, path, suffix))
        out.append((name, PROP + '/' + src, '/system/' + dest))
    return out

def blob_list(repo):
    """[(файл в дереве AOSP внутри proprietary/, [пути на планшете], необязательный)]."""
    files = {}
    def add(src, dev, optional):
        e = files.setdefault(src, {'devs': [], 'optional': True})
        e['optional'] = e['optional'] and optional
        if dev and dev not in e['devs']:
            e['devs'].append(dev)
    with open(os.path.join(repo, VENDOR, 'picasso-vendor.mk')) as f:
        stack, packages = [], set()
        for line in logical_lines(f.read()):
            stack = track(line, stack)
            m = re.match(r'\s*PRODUCT_PACKAGES\s*\+?=\s*(.*)$', line)
            if m:
                for name in m.group(1).split():
                    packages.add((name, any(stack)))
    with open(os.path.join(repo, VENDOR, 'proprietary', 'Android.mk')) as f:
        mods = modules(f.read())
    names = set(m[0] for m in mods)
    for name, optional in packages:
        if name not in names:
            sys.exit('tools/blobs.py: модуль %s из picasso-vendor.mk не описан в proprietary/Android.mk' % name)
    for name, src, dev in mods:
        for pkg, optional in packages:
            if pkg == name:
                add(src, dev, optional)
    # PRODUCT_COPY_FILES из device-деревьев с источником внутри proprietary/
    for mk in sorted(glob.glob(os.path.join(repo, 'device', '*', '*', '*.mk'))):
        with open(mk) as f:
            stack = []
            for line in logical_lines(f.read()):
                stack = track(line, stack)
                if 'PRODUCT_COPY_FILES' not in line:
                    continue
                for src, dst in re.findall(r'(\S+):system/(\S+)', line):
                    if src.startswith(PROP + '/'):
                        add(src, '/system/' + dst, any(stack))
    return sorted((src, e['devs'], e['optional']) for src, e in files.items())

def dest_path(aosp, rel):
    return os.path.join(aosp, rel)

def short(rel):
    return rel[len(PROP) + 1:]

def cmd_list(a):
    for rel, devs, optional in blob_list(a.repo):
        print('%s\t%s\t%s' % (short(rel), ','.join(devs), 'необязательный' if optional else 'обязательный'))
    return 0

def cmd_check(a):
    bad = [(rel, devs) for rel, devs, optional in blob_list(a.repo)
           if not optional and not (os.path.isfile(dest_path(a.aosp, rel)) and os.path.getsize(dest_path(a.aosp, rel)) > 0)]
    gone = [rel for rel, devs, optional in blob_list(a.repo)
            if optional and not os.path.isfile(dest_path(a.aosp, rel))]
    if gone:
        print('необязательные файлы не найдены (прошивка соберётся без них): %s' % ', '.join(short(r) for r in gone))
    if bad:
        print('ПРОПРИЕТАРНЫХ ФАЙЛОВ НЕТ: %d обязательных в %s/' % (len(bad), PROP), file=sys.stderr)
        for rel, devs in bad:
            print('  %-52s <- %s' % (short(rel), ','.join(devs)), file=sys.stderr)
        return 1
    print('обязательные проприетарные файлы на месте: %d' % (len(blob_list(a.repo)) - len([1 for r, d, o in blob_list(a.repo) if o])))
    return 0

def cmd_extract(a):
    adb = [a.adb] + (['-s', a.serial] if a.serial else [])
    version = subprocess.run(adb + ['shell', 'getprop', 'ro.build.version.release'], capture_output=True, text=True)
    device = (version.stdout or '').strip() or '?'
    print('Планшет: Android %s%s' % (device, ', serial ' + a.serial if a.serial else ''))
    want = blob_list(a.repo)
    total_bytes = 0
    missing = []
    for rel, devs, optional in want:
        dst = dest_path(a.aosp, rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        got = None
        for dev in devs:
            exists = subprocess.run(adb + ['shell', 'test -s %s && echo yes' % dev], capture_output=True, text=True)
            if exists.stdout.strip() != 'yes':
                continue
            tmp = dst + '.part'
            if os.path.exists(tmp):
                os.remove(tmp)
            if subprocess.run(adb + ['pull', dev, tmp], capture_output=True).returncode == 0 and os.path.getsize(tmp) > 0:
                os.rename(tmp, dst)
                got = dev
                break
        if got:
            size = os.path.getsize(dst)
            total_bytes += size
            print('  %-52s %9d  <- %s%s' % (short(rel), size, got, '  (необязательный)' if optional else ''))
        else:
            missing.append((rel, devs, optional))
    print('\nИзвлечено: %d из %d файлов, %.1f МБ' % (len(want) - len(missing), len(want), total_bytes / 1e6))
    if missing:
        req = [m for m in missing if not m[2]]
        print('НЕ НАЙДЕНО на планшете (%d):' % len(missing))
        for rel, devs, optional in missing:
            print('  %-52s искали в %s%s' % (short(rel), ','.join(devs), '  (необязательный)' if optional else ''))
        if req:
            print('Нужен планшет с уже установленной этой прошивкой.')
            return 1
    return cmd_check(a)

def cmd_md5(a):
    for rel, devs, optional in blob_list(a.repo):
        p = dest_path(a.aosp, rel)
        if os.path.isfile(p):
            h = hashlib.md5()
            with open(p, 'rb') as f:
                for chunk in iter(lambda: f.read(1 << 20), b''):
                    h.update(chunk)
            print('%s  %s' % (h.hexdigest(), short(rel)))
    return 0

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('command', choices=('list', 'check', 'extract', 'md5'))
    ap.add_argument('--aosp', help='корень дерева AOSP (куда извлекаются файлы)')
    ap.add_argument('--repo', default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))), help='клон репозитория (по умолчанию — тот, где лежит скрипт)')
    ap.add_argument('--serial', help='serial устройства adb, если подключено несколько')
    ap.add_argument('--adb', default='adb', help='исполняемый файл adb (по умолчанию — из PATH)')
    a = ap.parse_args()
    if a.command != 'list' and not a.aosp:
        ap.error('--aosp обязателен')
    sys.exit({'list': cmd_list, 'check': cmd_check, 'extract': cmd_extract, 'md5': cmd_md5}[a.command](a))

if __name__ == '__main__':
    main()
