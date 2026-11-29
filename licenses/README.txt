Paint3D - Third-party licenses
================================

This folder is copied into the portable distribution.

Qt 6.12.1
---------
This application uses the Qt framework (Qt Core, Qt Gui, Qt Widgets) under the
GNU Lesser General Public License version 3 (LGPL v3).
Qt is dynamically linked; the Qt DLLs shipped next to Paint3D.exe may be
replaced by the user with compatible builds.

  Qt source code : https://download.qt.io/official_releases/qt/
  LGPL v3 text   : https://www.gnu.org/licenses/lgpl-3.0.html

TODO (before the first release):
  - Add LGPL-3.0.txt and GPL-3.0.txt (full license texts) to this folder
  - Add license files for each dependency:
      volk (MIT), VulkanMemoryAllocator (MIT), glm (MIT),
      assimp (BSD-3-Clause) and its dependencies
        (zlib, minizip, pugixml, rapidjson, poly2tri, clipper, kubazip, utfcpp),
      stb (MIT / Public Domain)
