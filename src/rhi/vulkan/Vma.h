#pragma once

// VMA（GPU メモリの確保。#28）を volk と一緒に使うためのヘッダ。VMA はこのヘッダから読み込む
//   volk.h を先に読み込んでおくと、VMA の vmaImportVulkanFunctionsFromVolk が使えるようになる。

#include <volk.h>

// volk.h より後に読み込む
#include <vk_mem_alloc.h>
