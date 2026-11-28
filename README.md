# Android 7.1.2 для Acer Iconia Tab A500/A501 (picasso, NVIDIA Tegra 2)

**Единый репозиторий: ядро + device trees + патчи платформы + vendor + инструменты.**
Всё для самостоятельной сборки прошивки Nougat для планшета 2011 года — в одном клоне;
проприетарные файлы извлекаются с планшета. Magisk (root без NEON) — отдельный репозиторий
[magisk-picasso-noNEON](https://github.com/beeline09/magisk-picasso-noNEON).

**База — официальная AOSP `android-7.1.2_r8`.** `setup.sh` превращает её в дерево прошивки:
по одному патчу на проект (28 патчей — правки порта), device-деревья, hardware, vendor
и четыре проекта, которых нет в манифесте AOSP.

**Проверено** (28.11.2026): сборка из чистого клона на чистом дереве r8 даёт ту же систему,
что установлена на устройстве, — 1866 из 1878 общих файлов совпадают байт-в-байт, остальные
отличаются только датой и путём сборки, идентификаторами сборки и строками версий; ядро —
те же конфигурация, набор символов и DTB, что у проверенного на устройстве. Сверх выпущенных
zip (r3, r4) добавлены датчики (`sensors.tegra.so`, `libakm.so`, объявление компаса), GPS
и камеры (см. ниже).
На устройстве работают: загрузка, Wi-Fi, Bluetooth, звук, тач, GL, все сайты (245 корней CA),
датчики (акселерометр, гироскоп, ориентация, свет), автоповорот, автояркость, GPS,
камеры (задняя и фронтальная: превью, фото, видео со звуком).

**Компас** даёт верные показания после калибровки движением («восьмёрка» ~20 с); на
неподвижном планшете сразу после загрузки показывает около нуля, а сообщаемая точность
всегда 0 — так устроен этот HAL.

**GPS** (чип Broadcom BCM4751): работает. HAL взят из штатной прошивки Acer, демон glgps —
из неё же (он не-PIE, поэтому линкеру дан список исключения). Служба `gps-daemon` стартует
при загрузке от пользователя `gps`; когда приложение запрашивает координаты, фреймворк
открывает сеанс через HAL, демон связывается с чипом (`4751 A2 detected`) и непрерывно
обменивается с ним данными — NMEA и статус спутников приходят в приложение. В помещении
видно не больше одного спутника, так что координаты появляются только там, где есть приём.
На уже установленной прошивке r3/r4 GPS ставится без перепрошивки: `adb remount`, затем
четыре файла из собранного zip — `/system/bin/linker`, `/system/lib/hw/gps.tegra.so`,
`/system/etc/gps/gpsconfig.xml`, `/system/etc/init/picasso-gps.rc` — и перезагрузка.

**Камеры** (сенсоры MT9P111 и MT9D115): в системном приложении Camera2 работают
фото и видео на обеих камерах. HAL взят из штатной прошивки Acer и работает через
обёртку `camera.tegra` с двумя прослойками; превью продолжается после снимка, камера
освобождается сразу после выхода из приложения. Видео кодируется программно
(аппаратного кодера у Tegra 2 нет): 640×480, 10–15 кадров в секунду в зависимости
от сюжета; кадры, которые кодер не успевает, пропускаются, поэтому конец записи
не обрезается. Звук пишется со встроенного микрофона, с подключённой гарнитурой —
с её микрофона; параметры записи — как в штатной прошивке Acer.

На уже установленной прошивке r3/r4 камеры и звук записи ставятся без перепрошивки:
`adb remount`, затем 29 файлов из собранного zip — обёртка и HAL камеры, прослойки,
`nvcamera.conf`, `picasso-camera.rc`, прошивки сопроцессора AVP, `libstagefright.so`,
`libstagefright_omx.so`, `libstagefright_soft_avcenc.so`, `audio.primary.tegra.so`,
`media_profiles.xml` — и перезагрузка; `lib/libstagefrighthw.so` удалить.

Попутно исправлены две ошибки драйвера сопроцессора AVP в ядре, из‑за которых
примерно на каждой восьмой загрузке зависала служба мультимедиа — не было ни звука,
ни камеры до перезагрузки.

Устройство, состав стека и исправления в ядре описаны в
`device/acer/picasso/camera/README.md`; отдельно исправлены две вещи, без которых
мультимедиа-стек NVIDIA не работает: прошивки сопроцессора AVP ставятся под именами,
по которым их запрашивает ядро (до этого они ставились как `fw_nvmm_*_axf`,
`fw_nvrm_avp_bin`), и создаётся узел `/dev/tegra_avpchannel`. Плагин OMX NVIDIA
(`libstagefrighthw`) больше не ставится: на Android 7 его декодеры портят кучу
mediaserver при первом же опросе.

## Что здесь

```
acer-iconia-tab-a50x-android-7-1-2/
├── setup.sh                  ← подготовка дерева AOSP — запускать из корня AOSP
├── build-all.sh              ← полный конвейер: ядро → система → CWM-zip
├── extract-blobs.sh          ← проприетарные файлы с планшета (1 раз)
├── device/
│   ├── acer/picasso/         ← device tree (BoardConfig, init.rc, Wi-Fi, +105 сертификатов)
│   └── samsung/p4-common/    ← платформа Tegra 2 (decatf)
├── vendor/
│   ├── acer/picasso/         ← make-файлы вендора Acer (сами файлы — extract-blobs.sh)
│   └── decatf/               ← открытые компоненты: webview, Launcher3, busybox, addon.d
├── kernel/acer/picasso/      ← ЯДРО 3.8.13.28 (Thor/digetx + бэкпорты для 7.1)
│   └── build.sh              ← host-tools (фикс GCC 10+) включены, DTB-склейка
├── hardware/
│   ├── broadcom/             ← драйверы Wi-Fi/BT bcmdhd (исходники)
│   └── libhardware_legacy/   ← Wi-Fi HAL (wifi_set_mode)
├── patches/                  ← по одному патчу на проект (28): полный diff
│   │                            «чистый android-7.1.2_r8 → прошивка»
│   └── bionic.patch, frameworks__base.patch, system__bt.patch, …
├── aosp-gaps/                ← проекты, которые repo sync «молча пропускает»
│   └── build/kati, soong, blueprint, external/v8, lld, …
├── aosp-extra/               ← проектов нет в манифесте AOSP, но они входят в прошивку:
│   └── packages/apps/Browser, external/busybox, external/libjaunt,
│       external/arm-tcg (транслятор NEON для mediadrmserver)
└── tools/
    ├── blobs.py              ← список проприетарных файлов из make-файлов, проверка, извлечение
    ├── make-full-zip.py      ← CWM update-zip (все требования старого рекавери)
    ├── update-binary         ← edify-интерпретатор (ОБЯЗАТЕЛЕН для этого CWM)
    ├── META-INF/updater-script ← установочный скрипт (fixperms ДО запуска!)
    ├── fixperms/fixperms.sh
    └── neon_check.sh         ← аудит NEON/d16 (Tegra 2 = VFPv3-D16, БЕЗ NEON)
```

## Требования к машине

| Что | Минимум | Примечания |
|---|---|---|
| ОС | Linux x86_64 (Ubuntu 20.04+; WSL2 подходит) | case-sensitive FS |
| Диск | 250 ГБ | AOSP ~45 ГБ + out ~50 ГБ + ccache |
| RAM | 16 ГБ | jack съедает много |
| JDK | **8** | НЕ 9+; `apt install openjdk-8-jdk` или каталог `~/jdk8-old` |

## Подготовка окружения (один раз)

### 1. JDK 8
```bash
sudo apt install openjdk-8-jdk
# или отдельный каталог ~/jdk8-old — build-all.sh найдёт его сам
```

### 2. AOSP android-7.1.2_r8
```bash
mkdir ~/aosp && cd ~/aosp
repo init -u https://android.googlesource.com/platform/manifest -b android-7.1.2_r8 --depth=1
repo sync -j4          # НЕ -j20: Google отдаёт HTTP 429
```
Если часть проектов не докачалась — `setup.sh` разложит недостающее из `aosp-gaps/`.

### 3. Проприетарные файлы (НЕ в репо)
Нужен планшет с уже установленной этой прошивкой (например, из опубликованного zip) и adb:
```bash
./extract-blobs.sh ~/aosp       # → ~/aosp/vendor/acer/picasso/proprietary/
```
78 обязательных файлов: графика и мультимедиа NVIDIA, демон GPS, прошивки Wi-Fi/Bluetooth,
HAL подсветки. Отдельного списка нет — `tools/blobs.py` выводит его из make-файлов
`vendor/acer/picasso`. Пока файлов нет, `setup.sh` останавливается и перечисляет недостающее.
Необязательных файлов четыре. Два — датчики: на планшете с прошивкой, выпущенной до 28.11.2026,
их нет, тогда сборка получится без датчиков. Третий — HAL GPS `lib/hw/gps.tegra.so`
(26 396 байт, md5 `f9aa60e3f76ed3fc8127065ac542279a`): в выпущенных прошивках его не было,
возьмите его из штатной прошивки Acer (Android 4.0) и положите в тот же каталог
`vendor/acer/picasso/proprietary/lib/hw/`; без него сборка получится без GPS.
Четвёртый — HAL камеры `lib/hw/camera.vendor.tegra.so` (216 944 байт, md5
`00f9060304558bf910f46bc0a4572009`), из той же прошивки; без него сборка получится
без камеры.

### 4. Клон этого репо
```bash
git clone https://github.com/beeline09/acer-iconia-tab-a50x-android-7-1-2.git
```

## Сборка

### Всё одной командой
```bash
cd acer-iconia-tab-a50x-android-7-1-2
./build-all.sh ~/aosp        # → picasso-71-a50x-full.zip (~30–40 мин с ccache), журнал build-all.log
```

### По шагам
```bash
# 1) Ядро (GCC 4.8 из prebuilts — 4.9 раздувает за лимит 4 032 056 байт!)
cd acer-iconia-tab-a50x-android-7-1-2/kernel/acer/picasso
export PATH=~/aosp/prebuilts/gcc/linux-x86/arm/arm-eabi-4.8/bin:$PATH
./build.sh                          # → zImage-final (zImage + DTB склейка)
cp zImage-final ../../device/acer/picasso/kernel   # предсобранное ядро для AOSP (PREBUILT_KERNEL)

# 2) Подготовка дерева
cd ~/aosp
/path/to/repo/setup.sh              # device-деревья, патчи, hardware, vendor, aosp-gaps, aosp-extra

# 3) Система
export JAVA_HOME=<путь к JDK 8>
export PATH=$JAVA_HOME/bin:$PWD/prebuilts/python/linux-x86/2.7.5/bin:$PATH
export USE_CCACHE=1 CCACHE_DIR=~/ccache
source build/envsetup.sh
lunch picasso-userdebug
mkdir -p out/target/product/picasso
cp device/acer/picasso/kernel out/target/product/picasso/kernel
make -j$(nproc)

# 4) Сертификаты (conscrypt затирает PRODUCT_COPY_FILES)
cp device/acer/picasso/cacerts/* out/target/product/picasso/system/etc/security/cacerts/

# 5) CWM-zip (boot.img берётся из out/)
python3 /path/to/repo/tools/make-full-zip.py ~/aosp my-rom.zip
```

## Установка

1. CWM Recovery → install → файл из **`/sdcard/0/Download/`**
2. Скрипт: format /system (wipe) → система → симлинки → fixperms → dd boot
3. Root: отдельным zip'ом [magisk-picasso-noNEON](https://github.com/beeline09/magisk-picasso-noNEON)

## Подводные камни

| Проблема | Решение здесь |
|---|---|
| NEON на Tegra 2 → SIGILL | только vfpv3-d16; для Magisk см. его репо |
| GCC 10+ yylloc | предсобранные host-tools в kernel/scripts/ |
| Ядро не собирать внутри AOSP | PREBUILT_KERNEL: build-all.sh собирает ядро отдельно и подкладывает zImage-final |
| repo sync «successfully» без части проектов | aosp-gaps/ — раскладываются setup.sh |
| Browser, busybox, libjaunt, arm-tcg нет в манифесте AOSP | aosp-extra/ — раскладываются setup.sh |
| `setup.sh`: «ПРОПРИЕТАРНЫХ ФАЙЛОВ НЕТ» | не выполнен extract-blobs.sh — нужен планшет с этой прошивкой |
| `setup.sh`: «патч не применился» | дерево AOSP не чистое android-7.1.2_r8 — пересинхронизируйте |
| при добавлении проекта в репо часть файлов «не добавляется» | их скрывает .gitignore самого проекта (busybox `Config.in`) — `git add -f` |
| v8/*.mk скрыты .gitignore | при правке aosp-gaps — `git add -f` |
| cacerts затёрты conscrypt | пост-шаг cp в build-all.sh |
| Wi-Fi HAL wifi_set_mode | hardware/libhardware_legacy в репо |
| демон из старой прошивки — не-PIE, линкер 7.1 его отвергает | список исключений для линкера: `device/acer/picasso/linker/` + `LINKER_NON_PIE_EXECUTABLES_HEADER_DIR` в BoardConfig |
| правила из `init.p3.rc` (p4-common) не действуют | init этот файл не импортирует; правила picasso — в `init.picasso.rc` и `/system/etc/init/picasso-*.rc` |
| штатное приложение «Музыка» падает при запуске | AOSP 7.1 открывает его настройки с `MODE_WORLD_READABLE`, который запрещён с Android 7 — патч `packages__apps__Music.patch` |
| в меню нет значка «Файлы» | обозреватель файлов DocumentsUI в AOSP подписан «Загрузки» — оверлей `device/acer/picasso/overlay/` |
| запись видео обрывается, файл пуст | HAL камеры 4.0 отдаёт кадры пикселями вместо дескрипторов: обёртка отказывает от режима метаданных, `TARGET_CAMCORDER_GRALLOC_SOURCE := false` в BoardConfig, пресет скорости кодера `TARGET_SW_AVC_ENC_FASTEST`, сброс кадров, отставших от кодера, — патч `frameworks__av.patch` |
| условие по `TARGET_DEVICE` в файле продукта не срабатывает | переменная задаётся после чтения файлов продукта; свой файл профилей выбирает переменная `CAMCORDER_PROFILES_XML`, которую задаёт сам продукт |
| записи без звука | HAL p4-common ищет контролы микшера Galaxy Tab (`Capture MIC Path`, `Input Source`); путь захвата кодека WM8903 настраивается в `device/samsung/p4-common/libaudio/audio_hw.c` |
| CWM abort: zip-флаги | python-zipfile, flags 0x0, БЕЗ подписи, update-binary первый |
| CWM abort: нет update-binary | tools/update-binary (edify ELF) в zip |

## Что работает

UI 1280×800, тач, звук, Wi-Fi BCM4329, Bluetooth+A2DP, все сайты (245 корней),
root через Magisk-noNEON, TRIM eMMC, GL-диспетчеризация, датчики (акселерометр,
гироскоп, ориентация, свет), автоповорот, автояркость, GPS (Broadcom BCM4751: сеанс,
NMEA, статус спутников), камеры (задняя и фронтальная: превью, фото, видео со звуком).

## Благодарности

- [**ThinkTwice**](https://github.com/ThinkTwice) (Thor), [**digetx**](https://github.com/digetx) — TegraOwners, ядро 3.8.13.28
- [**decatf**](https://github.com/decatf) — p4-common 7.1.2, device trees, vendor компоненты, libjaunt
- [**LineageOS**](https://www.lineageos.org/) — Browser; [**OmniROM**](https://omnirom.org/) — сборка busybox
- [**topjohnwu**](https://github.com/topjohnwu) — Magisk

## Лицензии

Ядро GPL-2; device trees, патчи, vendor — Apache-2.0 (AOSP). Проприетарные файлы
извлекаются с устройства каждым владельцем.
