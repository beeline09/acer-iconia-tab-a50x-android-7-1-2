# Camera of the Acer Iconia Tab A500/A501 on Android 7.1

The sensors of the tablet (rear MT9P111 with the AD5820 focuser, front MT9D115)
are served by the camera HAL module of the Acer ICS firmware through the
`camera.tegra` wrapper (`device/samsung/p4-common/camera`).

## Files of the firmware

| File | Purpose |
| --- | --- |
| `system/lib/hw/camera.tegra.so` | wrapper: loads the HAL below and adapts it to the framework |
| `system/lib/hw/camera.vendor.tegra.so` | the HAL of the Acer ICS firmware (proprietary) |
| `system/lib/libcamerahal_shim.so` | `CameraHalShim.cpp` of this directory |
| `system/lib/libmedia_shim.so` | `media_shim.cpp` of this directory |
| `system/lib/libutils_shim.so`, `libgui_shim.so` | `device/samsung/p4-common/libshims` |
| `system/etc/nvcamera.conf` | sensors of the tablet for the HAL |
| `system/etc/init/picasso-camera.rc` | `LD_SHIM_LIBS` and `/dev/tegra_avpchannel` |
| `system/etc/firmware/nvrm_avp.bin`, `nvmm_*.axf` | software of the AVP coprocessor |

## How it works

* The HAL and its NVIDIA libraries are built against Android 4.0 and are
  linked with the compatibility shims listed in `LD_SHIM_LIBS`
  (`bionic/linker`: the second library of a pair joins the dependency group
  of the first one). The variable is read by the linker once per process,
  so `picasso-camera.rc` exports it globally.
* The HAL constructs objects of libutils classes in its own code and then
  calls the system implementation on them. Since Android 6 `VectorImpl` has
  another set of virtual functions, so a `CameraParameters` object built by
  the HAL lost its entries and the HAL rejected every `setParameters`.
  `libcamerahal_shim` is loaded together with the HAL and redirects the HAL's
  references to the `CameraParameters` methods to wrappers that give the
  object the vtable pointer of the system implementation first.
* `libmedia_shim` provides the audio interface signatures of Android 4.0
  that `libnvomx.so` is linked against.
* The HAL does not set a still image format by itself and rejects a
  parameter set without one; the wrapper adds `picture-format=jpeg` when the
  framework passes the parameters back unchanged. The wrapper also answers
  the focus move callback command, which the HAL of Android 4.0 does not
  know, and does not hand an incompletely opened device to the framework.
* The HAL keeps the preview buffers it dequeues first and hands them back
  through its window; the end of stream reaches it only with a buffer that
  comes out of its graph. Two things break this: after a still capture the
  framework sets the preview window again, and the HAL then allocates the
  preview buffers a second time and fails; and the system camera application
  releases its preview surface before the camera, so the window stopped
  taking buffers and the HAL waited for the end of stream and for the
  disabling of its ports with a 10 second timeout each. The wrapper therefore
  hands the HAL a proxy window of its own (`PreviewProxy` in `CameraWrapper.cpp`)
  and only swaps the window of the framework behind it. Buffers the window of
  the framework no longer takes are kept by the proxy and handed out again.
* The HAL lists the torch mode for the rear camera, but the tablet has no
  flash unit. The wrapper removes the mode from the parameters: with it
  listed, the camera service opens the camera to update the torch status
  every time a client registers with it.
* The HAL lists its sensors in `nvcamera.conf` by device node names of the
  kernel drivers of the sensors.
* Opening a camera starts the NvMM service on the AVP coprocessor. The
  kernel loads its software with `request_firmware()` by the names the
  libraries ask for (`nvrm_avp.bin`, `nvmm_manager.axf`, ...), and
  `libnvavp.so` opens `/dev/tegra_avpchannel`, while the AVP driver is
  registered as `tegra_avp`.
* The NVIDIA OMX plugin (`libstagefrighthw`) is not installed: on Android 7
  its decoder components corrupt the heap of mediaserver as soon as they
  are probed. Software codecs of the platform are used instead.

## Extracting the HAL

The HAL is optional in the same way as the sensors and GPS HALs: it is not
kept in the repository. Take it from the stock Acer firmware for the A500/A501
(the file is also present in recovery images of CyanogenMod 12.1 for these
tablets), check the fingerprint and pull it with `extract-blobs.sh`, which
expects it at `lib/hw/camera.vendor.tegra.so`:

    MD5 00f9060304558bf910f46bc0a4572009, 216944 bytes
    module id=camera, name="NVIDIA Development Platform Camera HAL"

## State

Both cameras take photos in the system camera application: the HAL delivers
the JPEG (2592x1944 from the rear camera, 1600x1200 from the front one) and
the preview continues after the capture, so photos can be taken one after
another. The camera is released within a fraction of a second after the
application closes it or is stopped.

The driver of the AVP coprocessor waits for its service thread without a
timeout. If the coprocessor does not answer after a reset, the thread never
leaves its wait, and closing the device ends in an endless wait in the
kernel: the process of mediaserver stays in state D until reboot. This was
observed once, at boot: the camera service did not come up. The camera
service itself opens both cameras at boot for the torch check. Hardware
video decoding is not available.
