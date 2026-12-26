#!/usr/bin/env -S PYTHONPATH=../../../tools/extract-utils python3
#
# SPDX-FileCopyrightText: 2024 The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

import hashlib
import os

from extract_utils.fixups_blob import (
    blob_fixup,
    blob_fixups_user_type,
)
from extract_utils.tools import (
    patchelf_version_path_map,
)
from extract_utils.utils import (
    run_cmd,
)
from extract_utils.fixups_lib import (
    lib_fixups,
)
from extract_utils.main import (
    ExtractUtils,
    ExtractUtilsModule,
)


def mpbase_use_padding_shim(ctx, file, file_path, *args, **kwargs):
    # Route libmpbase's malloc/realloc through libmpbase_shim, which pads
    # large allocations (the refocus engine reads past their end).
    syms = f'{file_path}.syms'
    with open(syms, 'w') as f:
        f.write('malloc mpbase_shim_malloc\nrealloc mpbase_shim_realloc\n')
    run_cmd([patchelf_version_path_map['0_18'], '--rename-dynamic-symbols', syms, file_path])
    os.remove(syms)


def byte_patch(sha_in, sha_out, patches):
    # Write raw bytes at file offsets, checking the stock and the patched
    # SHA-256 so a different blob is rejected instead of corrupted.
    def fixup(ctx, file, file_path, *args, **kwargs):
        with open(file_path, 'rb') as f:
            data = bytearray(f.read())
        if hashlib.sha256(data).hexdigest() != sha_in:
            raise ValueError(f'{file_path}: unexpected stock blob')
        for offset, new in patches:
            new = bytes.fromhex(new)
            data[offset:offset + len(new)] = new
        if hashlib.sha256(data).hexdigest() != sha_out:
            raise ValueError(f'{file_path}: patch result mismatch')
        with open(file_path, 'wb') as f:
            f.write(data)

    return fixup


# Camera smoothness and stability patches by QCerberusQ (Boreas), module v1.7.
CHI_OVERRIDE_PATCHES = [
    # Camera 120: the wide camera is no longer always on.
    (0x39654, '00000000'),
    # Pipeline deactivate: skip only the wide camera's hardware stream-off,
    # and keep its RAW buffers for a multi-frame photo still in progress.
    (0xe52bc, 'c00600d1e00400b4e2db40f9404040f9010040f91f2003d5'),
    (0xe5704, '0d000014'),
    (0xe599c, '10feff17'),
    # Zoom dial: wake the ultra-wide only below 0.98x instead of 1.4x.
    (0xc157c, 'f1fde7f2'),
    # A video request from another app with only preview and video streams
    # drops the EIS3 template whose photo target crashed the HAL.
    (0xf27f0, '01e8ff54'),
    # After a photo on camera 120, run the preview at 8-20 fps for about
    # 2 s so the photo finishes sooner (code in the unused segment tail).
    (0x122ba0, '901f41b91f06007181000054110900f0d005805230020fb9f30315aaedfdfe17'
               '090900f02a014fb9aa010034770000b54a0500512a010fb95fa10071080100'
               '54220100108b2740f9800340f9a10080522100a0724300805260013fd67c02'
               '40b90c08ff170800000014000000'),
    (0xe236c, '0d020114'),
    (0xe4c2c, 'e5f70014'),
    # A crop larger than the camera's own sensor becomes the full sensor
    # (0.6x reset the camera), for the active cameras and the default one
    # (code in the unused segment tail).
    (0xc03e0, '0c8a0114'),
    (0x122c10, 'a252298b3f05003180010054ea3340f90b2380522a29ab9b4cb55729461c4129'
               'df000c6b6c000054ff000d6b6d0000545f7c00294c340129e775fe17'),
    (0xbffc8, '218b0114'),
    (0x122c4c, 'e903162a4250298b3f05003180010054ea3340f90b2380522a29ab9b4cb55729'
               '461c4129df000c6b6c000054ff000d6b6d0000545f7c00294c340129d174fe17'),
]

ARCSAT_PATCHES = [
    # Fallback judge: with the wide camera as master at about 2x or more,
    # use its own lux; use the tele camera's own focus distance when the
    # tele camera is in use. Unused debug log calls make room for the code.
    (0x3650, '2a134ab9303744bd11f02f1e0022311e40a9417a25000014'),
    (0x36f4, '0a0000147b029b1a264b3b8bca9449bd2aef09bd2b0b4ab95f0900716009427a'
             '8c16931a18000014'),
    (0x3774, '0b000014274b2c8be2a849b922eb09b9b9ffff17ec6644b9ec978c1aec6604b9'
             '9f210071ec379f1a04030014'),
    (0x39a0, '1f2003d5'),
    (0x3a30, '1f2003d5'),
    (0x3a68, '1f2003d5'),
    (0x3e98, '1f2003d5'),
    # UpdateLPM: standby for the camera that is not in use at 0.6x and 2x
    # (one active frame in 16), tele standby in low-light fallback.
    (0x435c, '45050054'),
    (0x4368, '88124ab9890a4ab98bb244f90a03180b1f01096b00014a7aea179f1a7f0100f1'
             '001b417aea038a1a784600b96a5200b9765e00b91f01096b0009417a600940fa'
             'f8fcff174c0000346c5e00b9'),
    (0x43b8, '685240b928010034e86244b908050011e86204b91f0d0072810000547f5200b9'
             '020000141f2003d5'),
    (0x4400, '0a0000144028291e0820201e650000547f5200b9ddfcff1788124ab9890a4ab9'
             '8bb244f9deffff17'),
    (0x4728, '1f2003d5'),
]

# Front camera auto-HDR: keep a 0 degree angle at 0 instead of 360, which
# the ArcSoft library rejected with the phone on its side.
AIASD_PATCHES = [
    (0x51ec, 'a97c40b9'),
    (0x51f4, '3ba10551'),
    (0x5214, '2409407a'),
    (0x521c, '39059b5a'),
]


# Rear HDR at 2x and 3.2x: ArcSoft dropped the dark and bright frames when its
# motion fit failed, leaving burnt or black photos.
ARCSOFT_HDR_PATCHES = [
    # Longer code segment, on file and in memory.
    (0x60, '00605f0000000000'),
    (0x68, '00605f0000000000'),
    # Fit failed: keep the frame, with the best guess.
    (0x5a890, '1f2003d5'),
    # Guess covers too little of the picture: continue with no movement.
    (0x5a900, '006b1614'),
    (0x5f5500, '00e4006f01106e1ea0033aada183983ca087396dff94e917'),
    # New name (SONAME ends in rangO.so): hdrnet/ has the original one.
    (0x1a14, '4f'),
]

# Front camera remosaic client/server, built against a 2019 libbinder.
REMOSAIC_PATCHES = [
    # android::Parcel grew from 104 to 112 bytes: give the two Parcels on
    # BpRemosaicDaemon::request()'s stack room of their own.
    (0xcee8, 'ff030ed1'),
    (0xcf20, 'e0830b91'),
    (0xcf28, 'e0030991'),
    (0xcf88, 'e0830b91'),
    (0xcfa4, 'e2830b91'),
    (0xcfc0, 'e2830b91e3030991'),
    (0xcfd8, 'e0030991'),
    (0xcfe0, 'e0030991'),
    (0xcffc, 'e0030991'),
    (0xd004, 'e0830b91'),
    (0xd028, 'ff030e91'),
    # Received fds belong to the Parcel and fdsan aborts on a second close:
    # dup them (code in the unused segment tail, covered by the longer LOAD).
    (0x98, '440b0100'),
    (0xa0, '440b0100'),
    (0xc5b0, '5c110094'),
    (0xc7d4, 'd3100094'),
    (0xc7e0, 'd0100094'),
    (0x10b20, 'fd7bbfa9c7dcff97a000f837c1808052020080d2280380d2010000d4fd7bc1a8c0035fd6'),
]

# Stabilised 4K at 60 fps, the report that 1080p and 4K at 60 fps can be
# stabilised, and our own face finder.
CAMERA_HAL_PATCHES = [
    # The code segment also covers the added code at 0x60d8d0.
    (0xd0, '20f94e000000000020f94e00'),
    # Load our own face finder (megface/): libfaceoss.so and libfacepp_oss.so
    # instead of libmegface.so and libMegviiFacepp-0.5.2.so.
    (
        0x4907,
        '6c6962666163656f73732e736f006c69626661636570705f6f73732e736f0000'
        '00000000000000',
    ),
    # The unused tag xiaomi.capabilities.mfnr_bokeh_supported becomes
    # xiaomi.capabilities.videoStabilization.quality = 6@60 (1080p), 8@60 (4K).
    (0xdd390, '2e007175616c69747900000000000000000000000000005b'),
    (0x512088, 'a0d9fff041defff0006c1091'),
    (0x5120c8, 'c90080d2'),
    (0x5120d8, 'e2830191830080528907c0f20a0180d28a07c0f2e16b40b9e92b06a91f2003d5'),
    (0x616504, '0200000068876100'),
    (0x616584, '0100000008876100'),
    (0x617708, 'e12d0b00'),
    (0x617768, 'b4610600'),
    (0x617780, '92d30d0000000000010000000000000004000000'),
    # 4K video: at most 1350 input lines for the viewfinder. With 1512 the
    # second IFE's crop starts left of its image and the hardware stops.
    (0x2fb408, '32490c94'),
    (
        0x60d8d0,
        'ee8b40b9e95740f9291940f9ea0100583f010aeb61010054cca88052e91e1551'
        '3f8902719731971a491f15513f8902719a319a1ac91d15513f8902718e318e1a'
        'c0035fd61f2003d5566964656f346b45',
    ),
]

# EISv3 looks 30 frames ahead, but the IFE has 35 buffers and 3 to 4 are always
# being filled. Above 1080p at 60 fps look 20 frames ahead, so some stay free.
EISV3_PATCHES = [
    (0xd0, 'fc5f000000000000fc5f0000'),
    (0x57a8, 'fe110094'),
    (
        0x9fa0,
        'fc031eaa780f40f9898a40b9891a098b299d40b93fe11071e9010054600b40f9'
        'a10080522100a17242008052030000d063c01291842640f9beffff97c00000b4'
        '090440b93ff100716b00005489028052895a00b9fe031caac0035fd6',
    ),
]


blob_fixups: blob_fixups_user_type = {
    'vendor/lib64/hw/com.qti.chi.override.so': blob_fixup()
        .call(byte_patch(
            '23a5561ee8508b6715956a6c8d6bc7a5114a0bdddbee5db050177ecb33cc7ff0',
            '88e49e97635bbfb31c50a440a3f3911a03b66d4d697e384adb38ebf79002c4d7',
            CHI_OVERRIDE_PATCHES)),
    # SNPE's GPU runtime does not start on Mesa and the library then uses a
    # null network. Take the CPU where it picks the GPU.
    'vendor/lib64/libcamera_scene.so': blob_fixup()
        .call(byte_patch(
            '83fae2fba87cea82105f6fbe07bf0e28aba1a24bd07618597dec87432ad26c32',
            'f695430066487485dd22937318aeaa70afc7a2001706d146ff89b4de5e8d99af',
            [(0x18d80, 'f4031f2a')])),
    # New name (SONAME ends in sliO.so): bodyslim/ has the original one.
    'vendor/lib64/libarcsoft_bodysliO.so': blob_fixup()
        .call(byte_patch(
            '538372310b88a4807fab02e43d925d00a50bce18be81faaf8281cc9c9c8f14f5',
            '6b3b22ea49d229dd959b7a1251083effdaacc038efde878cfb28e893963180e5',
            [(0x24ba, '4f')],
        )),
    'vendor/lib64/libarcsoft_high_dynamic_rangO.so': blob_fixup()
        .call(byte_patch(
            '5d13827a24e5583da8def3f34974648628e775c31932928bac1ec66c91f20513',
            '0b1e42d858b8a886393124b7cdbf55701b0d1697fcbaf91c361f5037ec63184a',
            ARCSOFT_HDR_PATCHES)),
    'vendor/lib64/libarcsat.so': blob_fixup()
        .call(byte_patch(
            'f0c19342d7219e5d1d861098acbb4a4ff43a7324ee6e3bace0ce49ba1b9b2762',
            'e37c1f46dcc5f5cd976ec7b7d408a46eb207a2168519d6e9251232feced27c5f',
            ARCSAT_PATCHES)),
    # Preview frames skip distortion correction; photos are still corrected.
    'vendor/lib64/camera/components/com.altek.node.distortioncorrection.so': blob_fixup()
        .call(byte_patch(
            'c56ea94509856429512670c022a67e5625c6dee2ac6fa9c6a707db4dabbb4e9e',
            '6a2c763769b9101214f883eed984d93a86c0c859b788c5ee35234a26e1c52997',
            [(0x6bfc, '8a060014')])),
    'vendor/lib64/camera/components/com.mi.node.aiasd.so': blob_fixup()
        .call(byte_patch(
            '31429f2eaf13a0beee0a6cd5309589769624e15f2c4c9cab80fa2608fda20bf3',
            '52f5796ff56fb32e0aea512202a115a0e59642db4debe149ae9a06b2601a7629',
            AIASD_PATCHES)),
    'vendor/lib64/libremosaic_daemon.so': blob_fixup()
        .call(byte_patch(
            '43ba1a910dbda643f871ed0f79c5479501bcb35b38183bc4d7d84df87a4ebc3b',
            '47f6d6de1cf64919f9776a3301d3277bdb4b6573da3b06e78476c0d593471223',
            REMOSAIC_PATCHES)),
    'vendor/etc/init/init.batterysecret.rc': blob_fixup()
        .regex_replace('.*seclabel u:r:batterysecret:s0\n', ''),
    # The HAL skips its thermal-engine client if a setting is off; make that branch unconditional.
    'vendor/lib64/hw/camera.qcom.so': blob_fixup()
        .sig_replace('01 69 30 B6 22 2E 00 94', '48 03 00 14 22 2E 00 94')
        .call(byte_patch(
            'd15204654c4ded6431dcde54ea56330e659aa45be4becc50425a37c56fb08835',
            '0e625d265dd34e4d9859567506754d6811c7cda5bf613d7ccd293c89ea88d2f0',
            CAMERA_HAL_PATCHES)),
    'vendor/lib64/camera/components/com.qti.node.eisv3.so': blob_fixup()
        .call(byte_patch(
            '57798aa136c61ed8235e65f6f00ecf391da5501316a286ea3e6864d0b8581842',
            '7598eedf9ce3b8f93bedfbeea4ab23d765cb7afdd4eb1f0ae52eda795669c308',
            EISV3_PATCHES)),
    'vendor/lib64/camera/components/com.qti.node.watermark.so': blob_fixup()
        .add_needed('libpiex_shim.so'),
    'vendor/lib64/libmpbase.so': blob_fixup()
        .call(mpbase_use_padding_shim)
        .add_needed('libmpbase_shim.so'),
}  # fmt: skip

namespace_imports = [
    'device/xiaomi/raphael',
    'hardware/xiaomi',
    'vendor/qcom/opensource/display',
    'vendor/xiaomi/sm8150-common',
]

module = ExtractUtilsModule(
    'raphael',
    'xiaomi',
    blob_fixups=blob_fixups,
    lib_fixups=lib_fixups,
    namespace_imports=namespace_imports,
)

if __name__ == '__main__':
    utils = ExtractUtils.device_with_common(
        module, 'sm8150-common', module.vendor
    )
    utils.run()
