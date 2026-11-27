#!/bin/bash
# Подготовка дерева AOSP android-7.1.2_r8 для picasso (A500/A501)
# Запускать ИЗ КОРНЯ ДЕРЕВА AOSP:  /path/to/repo/setup.sh
set -e
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
AOSP_ROOT="$(pwd)"

echo "=== picasso setup: AOSP=$AOSP_ROOT, repo=$SCRIPT_DIR ==="
[ -d "$AOSP_ROOT/build/core" ] || { echo "FATAL: запустите из корня AOSP"; exit 1; }

# 1. Ядро: prebuilt-файл (собирается ОТДЕЛЬНО; внутри-AOSP сборка не поддерживается)
rm -rf kernel/acer/picasso
if [ -f "$SCRIPT_DIR/kernel/acer/picasso/zImage-final" ]; then
  cp "$SCRIPT_DIR/kernel/acer/picasso/zImage-final" "$SCRIPT_DIR/device/acer/picasso/kernel"
  echo "  kernel: zImage-final подложен"
else
  echo "  WARN: zImage-final не найден — соберите: ./build-all.sh (или kernel build.sh)"
fi


# 2. hardware: broadcom (драйверы Wi-Fi/BT bcmdhd) + libhardware_legacy (wifi HAL c wifi_set_mode)
mkdir -p hardware
rm -rf hardware/broadcom hardware/libhardware_legacy
cp -a "$SCRIPT_DIR/hardware/broadcom" hardware/
cp -a "$SCRIPT_DIR/hardware/libhardware_legacy" hardware/

# 3. Device trees
mkdir -p device/acer device/samsung vendor/acer
rm -rf device/acer/picasso device/samsung/p4-common
cp -a "$SCRIPT_DIR/device/acer/picasso" device/acer/
cp -a "$SCRIPT_DIR/device/samsung/p4-common" device/samsung/

# 4. Патчи платформы: по одному на проект (имя = путь проекта, «/» заменён на «__»),
#    полный git-binary diff «чистый android-7.1.2_r8 -> рабочее дерево»: правки
#    android-security и decatf, на которых собрано рабочее дерево, и наши.
#    Применяются в корне дерева; уже применённый патч пропускается.
shopt -s nullglob
PATCHES=("$SCRIPT_DIR"/patches/*.patch)
patch_err="$(mktemp)"
applied=0
for patchfile in "${PATCHES[@]}"; do
  if (cd "$AOSP_ROOT" && git apply --binary --whitespace=nowarn --reverse --check "$patchfile" 2>/dev/null); then
    continue
  fi
  if ! (cd "$AOSP_ROOT" && git apply --binary --whitespace=nowarn --check "$patchfile" 2>"$patch_err"); then
    echo "FATAL: $(basename "$patchfile") не применился (нужно чистое дерево android-7.1.2_r8):"
    head -5 "$patch_err"
    rm -f "$patch_err"
    exit 1
  fi
  (cd "$AOSP_ROOT" && git apply --binary --whitespace=nowarn "$patchfile")
  applied=$((applied+1))
done
rm -f "$patch_err"
echo "  патчи: применено $applied, пропущено (уже стояли) $((${#PATCHES[@]} - applied))"

# external/chromium-webview конфликтует с vendor-версией — убрать
[ -d external/chromium-webview ] && rm -rf external/chromium-webview && echo "  chromium-webview: удалён"

# 1b. Проекты, которых может не быть после repo sync (repo врёт об успехе):
#     раскладываются целиком из aosp-gaps/
GAPS_LIST="build/blueprint build/kati build/soong external/lld external/v8 frameworks/opt/emoji frameworks/opt/inputconnectioncommon packages/apps/Phone system/nvram tools/swt tools/tradefederation"
for g in $GAPS_LIST; do
  if [ -d "$SCRIPT_DIR/aosp-gaps/$g" ]; then
    mkdir -p "$(dirname "$g")"
    rm -rf "$g"
    cp -a "$SCRIPT_DIR/aosp-gaps/$g" "$(dirname "$g")/"
  fi
done
echo "  aosp-gaps: разложены"

# 1c. Проекты, которых нет в манифесте AOSP, но которые входят в прошивку
#     (Browser, busybox, libjaunt, arm-tcg из дерева decatf): раскладываются целиком из aosp-extra/
EXTRA_LIST="packages/apps/Browser external/busybox external/libjaunt external/arm-tcg"
for g in $EXTRA_LIST; do
  if [ -d "$SCRIPT_DIR/aosp-extra/$g" ]; then
    mkdir -p "$(dirname "$g")"
    rm -rf "$g"
    cp -a "$SCRIPT_DIR/aosp-extra/$g" "$(dirname "$g")/"
  fi
done
echo "  aosp-extra: разложены"

# 5. Тег для external/iw (git describe в version.sh) — только если корень дерева есть git-репозиторий
if [ -d .git ]; then git tag -a -f v4.1 -m v4.1 >/dev/null 2>&1 || true; fi

# 6. vendor: decatf (открытые компоненты) + make-файлы вендора Acer + проверка проприетарных файлов
rm -rf vendor/decatf
if [ -d "$SCRIPT_DIR/vendor/decatf" ]; then
  cp -a "$SCRIPT_DIR/vendor/decatf" vendor/
  echo "  vendor/decatf: разложен (webview, Launcher3, busybox, addon.d)"
else
  echo "  FATAL: нет vendor/decatf в репо"
  exit 1
fi
# В репо хранятся только make-файлы вендора Acer. Сами проприетарные файлы лежат в
# vendor/acer/picasso/proprietary/ дерева AOSP — их извлекает extract-blobs.sh <корень AOSP>
# с планшета, где уже установлена эта прошивка. Список файлов tools/blobs.py выводит из make-файлов.
mkdir -p vendor/acer/picasso/proprietary
cp -f "$SCRIPT_DIR/vendor/acer/picasso/picasso-vendor.mk" vendor/acer/picasso/
cp -f "$SCRIPT_DIR/vendor/acer/picasso/proprietary/Android.mk" vendor/acer/picasso/proprietary/
if ! python3 "$SCRIPT_DIR/tools/blobs.py" check --aosp "$AOSP_ROOT" --repo "$SCRIPT_DIR"; then
  echo "  FATAL: не хватает проприетарных файлов — без них прошивка не заработает."
  echo "         Подключите планшет с установленной прошивкой и выполните:"
  echo "         $SCRIPT_DIR/extract-blobs.sh $AOSP_ROOT"
  exit 1
fi

# 7. Проверка
ok=1
[ -f device/acer/picasso/AndroidProducts.mk ] && echo "AndroidProducts.mk OK" || ok=0
[ -f device/samsung/p4-common/p4-common.mk ] && echo "p4-common.mk OK" || ok=0
grep -q TARGET_PREBUILT_KERNEL device/acer/picasso/BoardConfig.mk && echo "PREBUILT_KERNEL OK" || ok=0
[ -f hardware/broadcom/wlan ] || [ -d hardware/broadcom/wlan ] && echo "broadcom OK" || ok=0
[ -f vendor/acer/picasso/picasso-vendor.mk ] && echo "picasso-vendor.mk OK" || ok=0
[ $ok = 1 ] && echo "=== SETUP OK ===" || { echo "SETUP_FAILED"; exit 1; }
