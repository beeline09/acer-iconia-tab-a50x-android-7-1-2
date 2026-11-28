# picasso vendor
PRODUCT_PACKAGES += libEGL_tegra
# PICASSO: libGLESv1_CM_tegra.so is a symlink to /system/lib/glv*tegra.so (device/acer/picasso/Android.mk)
# PICASSO: libGLESv2_tegra.so is a symlink to /system/lib/glv*tegra.so (device/acer/picasso/Android.mk)
PRODUCT_PACKAGES += lights.picasso
# Датчики ставятся, только когда их файлы извлечены с планшета: в прошивках, выпущенных до
# 28.11.2026, их не было, и взять эти два файла можно не с каждого устройства. Всё, что стоит
# внутри этого условия, tools/blobs.py считает необязательным.
ifneq (,$(wildcard vendor/acer/picasso/proprietary/lib/hw/sensors.tegra.so))
PRODUCT_PACKAGES += sensors.tegra libakm
endif
# GPS ставится на тех же условиях: HAL чипа BCM4751 в выпущенных прошивках не было, его
# берут из штатной прошивки Acer и кладут в lib/hw/ (см. README). Без него сборка — без GPS.
ifneq (,$(wildcard vendor/acer/picasso/proprietary/lib/hw/gps.tegra.so))
PRODUCT_PACKAGES += gps.tegra
endif
PRODUCT_PACKAGES += libardrv_dynamic
PRODUCT_PACKAGES += libcgdrv
PRODUCT_PACKAGES += libmllite
PRODUCT_PACKAGES += libmlplatform
PRODUCT_PACKAGES += libmpl
PRODUCT_PACKAGES += libnvasfparserhal
PRODUCT_PACKAGES += libnvaviparserhal
PRODUCT_PACKAGES += libnvavp
PRODUCT_PACKAGES += libnvcontrol_jni
PRODUCT_PACKAGES += libnvcpud
PRODUCT_PACKAGES += libnvcpud_client
PRODUCT_PACKAGES += libnvddk_2d
PRODUCT_PACKAGES += libnvddk_2d_v2
PRODUCT_PACKAGES += libnvdispmgr_d
PRODUCT_PACKAGES += libnvmm
PRODUCT_PACKAGES += libnvmm_asfparser
PRODUCT_PACKAGES += libnvmm_audio
PRODUCT_PACKAGES += libnvmm_aviparser
PRODUCT_PACKAGES += libnvmm_camera
PRODUCT_PACKAGES += libnvmm_contentpipe
PRODUCT_PACKAGES += libnvmm_image
PRODUCT_PACKAGES += libnvmm_manager
PRODUCT_PACKAGES += libnvmm_misc
PRODUCT_PACKAGES += libnvmm_msaudio
PRODUCT_PACKAGES += libnvmm_parser
PRODUCT_PACKAGES += libnvmm_service
PRODUCT_PACKAGES += libnvmm_utils
PRODUCT_PACKAGES += libnvmm_vc1_video
PRODUCT_PACKAGES += libnvmm_video
PRODUCT_PACKAGES += libnvmm_vp6_video
PRODUCT_PACKAGES += libnvmm_writer
PRODUCT_PACKAGES += libnvmmlite
PRODUCT_PACKAGES += libnvmmlite_audio
PRODUCT_PACKAGES += libnvmmlite_utils
PRODUCT_PACKAGES += libnvmmlite_video
PRODUCT_PACKAGES += libnvodm_dtvtuner
PRODUCT_PACKAGES += libnvodm_hdmi
PRODUCT_PACKAGES += libnvodm_imager
PRODUCT_PACKAGES += libnvodm_misc
PRODUCT_PACKAGES += libnvodm_query
PRODUCT_PACKAGES += libnvomx
PRODUCT_PACKAGES += libnvomxadaptor
PRODUCT_PACKAGES += libnvomxilclient
PRODUCT_PACKAGES += libnvos
PRODUCT_PACKAGES += libnvparser
PRODUCT_PACKAGES += libnvrm
PRODUCT_PACKAGES += libnvrm_graphics
PRODUCT_PACKAGES += libnvsm
PRODUCT_PACKAGES += libnvtvmr
PRODUCT_PACKAGES += libnvwinsys
PRODUCT_PACKAGES += libnvwsi
PRODUCT_PACKAGES += omxplayer
PRODUCT_PACKAGES += glgps_nvidiaTegra2android
PRODUCT_PACKAGES += fw_bcm4329_hcd
# Прошивки сопроцессора AVP ставятся под теми именами, по которым их запрашивает ядро
# (drivers/media/platform/tegra/avp/avp.c: request_firmware по имени библиотеки
# и "nvrm_avp.bin"); иначе сервис NvMM не стартует и HAL камеры не открывает устройства.
PRODUCT_PACKAGES += nvmm_aacdec
PRODUCT_PACKAGES += nvmm_adtsdec
PRODUCT_PACKAGES += nvmm_h264dec
PRODUCT_PACKAGES += nvmm_jpegdec
PRODUCT_PACKAGES += nvmm_jpegenc
PRODUCT_PACKAGES += nvmm_manager
PRODUCT_PACKAGES += nvmm_mp3dec
PRODUCT_PACKAGES += nvmm_mpeg4dec
PRODUCT_PACKAGES += nvmm_reference
PRODUCT_PACKAGES += nvmm_service
PRODUCT_PACKAGES += nvmm_sorensondec
PRODUCT_PACKAGES += nvmm_vc1dec
PRODUCT_PACKAGES += nvmm_wavdec
PRODUCT_PACKAGES += nvmm_wmadec
PRODUCT_PACKAGES += nvmm_wmaprodec
PRODUCT_PACKAGES += nvrm_avp
# Камера ставится на тех же условиях, что датчики и GPS: HAL камеры Acer из штатной
# прошивки кладут в lib/hw/camera.vendor.tegra.so (см. README). Без него сборка — без камеры.
ifneq (,$(wildcard vendor/acer/picasso/proprietary/lib/hw/camera.vendor.tegra.so))
PRODUCT_PACKAGES += camera.vendor.tegra
endif
