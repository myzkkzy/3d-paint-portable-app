3D Paint Portable App (3DPPA) - Third-party licenses
====================================================

3D Paint Portable App uses the third-party software listed below. This folder
is copied into the portable distribution (next to 3DPPA.exe) by
"cmake --install".

  licenses/
    README.txt                  this file
    qt/LGPL-3.0.txt             GNU Lesser General Public License v3
    qt/GPL-3.0.txt              GNU General Public License v3 (referenced by the LGPL v3)
    qt/THIRD-PARTY-NOTICES.txt  third-party components bundled in Qt
    third-party/<name>.txt      libraries statically linked through vcpkg
                                (added by "cmake --install" from each vcpkg port)
    environments/<name>.txt     environment lighting images (HDRI) in environments/


Qt 6.12.1
---------
3D Paint Portable App uses the Qt framework (Qt Core, Qt Gui, Qt Widgets, and
the modules and plugins they load) under the GNU Lesser General Public License
version 3 (LGPL v3). See qt/LGPL-3.0.txt and qt/GPL-3.0.txt.

  - Qt is dynamically linked. The Qt DLLs and plugins shipped next to
    3DPPA.exe are unmodified binaries of the official Qt 6.12.1 release
    (MSVC 2022 64-bit) and may be replaced by the user with compatible builds.
  - Qt source code:
      https://download.qt.io/official_releases/qt/6.12/6.12.1/
  - Qt licensing: https://www.qt.io/licensing/
  - Qt itself contains third-party components under their own licenses.
    See qt/THIRD-PARTY-NOTICES.txt and https://doc.qt.io/qt-6/licenses-used-in-qt.html

Qt is Copyright (C) The Qt Company Ltd. and other contributors.


Libraries linked through vcpkg
------------------------------
The following libraries are statically linked into 3DPPA.exe (or are
header-only). Their license texts are in third-party/<name>.txt.

  assimp                   BSD-3-Clause
    and its dependencies:
    clipper                BSL-1.0       (third-party/polyclipping.txt)
    kubazip                MIT           (also used directly for project files)
    minizip                Zlib
    poly2tri               BSD-3-Clause  (third-party/jhasse-poly2tri.txt)
    pugixml                MIT
    rapidjson              MIT
    utfcpp                 BSL-1.0
    zlib                   Zlib
  glm                      MIT (or Happy Bunny License)
  libpng                   libpng-2.0    (16-bit PNG export; uses zlib above)
  mikktspace               Zlib-style    (license text in the header)
  nlohmann-json            MIT
  spdlog                   MIT
  stb                      MIT / Public Domain
  volk                     MIT
  Vulkan-Headers           Apache-2.0 / MIT  (third-party/vulkan-headers.txt)
  VulkanMemoryAllocator    MIT           (third-party/vulkan-memory-allocator.txt)

Libraries added to vcpkg.json later are picked up automatically by
"cmake --install"; update this list when adding one.


Environment lighting images
---------------------------
The HDRI in environments/ lights the 3D view. It is released under CC0 1.0
(public domain). See environments/<name>.txt for the author and source.

  environments/studio_small_09_1k.hdr   Studio Small 09, Sergej Majboroda,
                                        Poly Haven, CC0 1.0


Microsoft runtime components
----------------------------
The following files are Microsoft redistributable components, distributed
under the license terms of Microsoft Visual Studio and the Windows SDK:

  - Visual C++ runtime (vcruntime140*.dll, msvcp140*.dll, concrt140.dll)

The Universal C Runtime (ucrtbase.dll) is part of Windows 10 and later and is
not included in this distribution.

Vulkan
------
3D Paint Portable App uses the Vulkan loader (vulkan-1.dll) installed by the
GPU driver. It is not included in this distribution.
