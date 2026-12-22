/* tests/gsp_layout.c: gsp_abi.h against NVIDIA's own headers; it only has to compile (tests/gsp_check.sh, with a checkout
   of open-gpu-kernel-modules at the firmware's version). */
#include "core/core.h"
#include "gpu/gsp/gsp_static_config.h"
#include "gpu/gsp/gsp_init_args.h"
#include "gsp/gsp_fw_wpr_meta.h"
#include "gpu/gsp/kernel_gsp.h"
#include "vgpu/rpc.h"
#define RPC_STRUCTURES
#define RPC_GENERIC_UNION
#include "g_rpc-structures.h"
#undef RPC_STRUCTURES
#undef RPC_GENERIC_UNION
#define RPC_MESSAGE_STRUCTURES
#define RPC_MESSAGE_GENERIC_UNION
#include "g_rpc-message-header.h"
#undef RPC_MESSAGE_STRUCTURES
#undef RPC_MESSAGE_GENERIC_UNION
#include "gpu/gsp/message_queue_priv.h"
#include "gpu/fsp/kern_fsp_cot_payload.h"
#include "fsp/fsp_nvdm_format.h"
#include "gsp/gspifpub.h"
#include "libos_init_args.h"
#include "msgq/msgq_priv.h"
#include "rmRiscvUcode.h"
#include "ctrl/ctrl2080.h"
#include "gsp_abi.h"

#define SIZE(o, t) _Static_assert(sizeof(struct o) == sizeof(t), #o " is not as large as " #t)
#define F(o, a, t, b) _Static_assert(__builtin_offsetof(struct o, a) == __builtin_offsetof(t, b) && sizeof(((struct o *)0)->a) == sizeof(((t *)0)->b), #o "." #a " is not " #t "." #b)
#define V(a, b) _Static_assert((a) == (b), #a " is not " #b)

SIZE(gsp_wpr, GspFwWprMeta);
F(gsp_wpr, magic, GspFwWprMeta, magic); F(gsp_wpr, revision, GspFwWprMeta, revision); F(gsp_wpr, image, GspFwWprMeta, sysmemAddrOfRadix3Elf);
F(gsp_wpr, image_size, GspFwWprMeta, sizeOfRadix3Elf); F(gsp_wpr, boot, GspFwWprMeta, sysmemAddrOfBootloader); F(gsp_wpr, boot_size, GspFwWprMeta, sizeOfBootloader);
F(gsp_wpr, boot_code, GspFwWprMeta, bootloaderCodeOffset); F(gsp_wpr, boot_data, GspFwWprMeta, bootloaderDataOffset); F(gsp_wpr, boot_manifest, GspFwWprMeta, bootloaderManifestOffset);
F(gsp_wpr, sig, GspFwWprMeta, sysmemAddrOfSignature); F(gsp_wpr, sig_size, GspFwWprMeta, sizeOfSignature); F(gsp_wpr, small_heap, GspFwWprMeta, nonWprHeapSize);
F(gsp_wpr, heap, GspFwWprMeta, gspFwHeapSize); F(gsp_wpr, frts_size, GspFwWprMeta, frtsSize); F(gsp_wpr, fb_size, GspFwWprMeta, fbSize); F(gsp_wpr, vga_size, GspFwWprMeta, vgaWorkspaceSize);
F(gsp_wpr, partitions, GspFwWprMeta, gspFwHeapVfPartitionCount); F(gsp_wpr, flags, GspFwWprMeta, flags); F(gsp_wpr, pmu_size, GspFwWprMeta, pmuReservedSize);
V(GSP_WPR_MAGIC, GSP_FW_WPR_META_MAGIC); V(1, GSP_FW_WPR_META_REVISION);
V(22 << 20, GSP_FW_HEAP_PARAM_OS_SIZE_LIBOS3_BAREMETAL); V(14 << 20, GSP_FW_HEAP_PARAM_BASE_RM_SIZE_GH100); V(96 << 10, GSP_FW_HEAP_PARAM_SIZE_PER_GB_FB); V(96 << 20, GSP_FW_HEAP_PARAM_CLIENT_ALLOC_SIZE);

SIZE(gsp_fmc_args, GSP_FMC_BOOT_PARAMS);
F(gsp_fmc_args, wpr.target, GSP_FMC_BOOT_PARAMS, bootGspRmParams.target); F(gsp_fmc_args, wpr.size, GSP_FMC_BOOT_PARAMS, bootGspRmParams.gspRmDescSize);
F(gsp_fmc_args, wpr.at, GSP_FMC_BOOT_PARAMS, bootGspRmParams.gspRmDescOffset); F(gsp_fmc_args, wpr.is_rm, GSP_FMC_BOOT_PARAMS, bootGspRmParams.bIsGspRmBoot);
F(gsp_fmc_args, libos.target, GSP_FMC_BOOT_PARAMS, gspRmParams.target); F(gsp_fmc_args, libos.at, GSP_FMC_BOOT_PARAMS, gspRmParams.bootArgsOffset);
V(GSP_COHERENT, GSP_DMA_TARGET_COHERENT_SYSTEM);

SIZE(gsp_cot, NVDM_PAYLOAD_COT);
F(gsp_cot, version, NVDM_PAYLOAD_COT, version); F(gsp_cot, size, NVDM_PAYLOAD_COT, size); F(gsp_cot, fmc, NVDM_PAYLOAD_COT, gspFmcSysmemOffset);
F(gsp_cot, frts_sys, NVDM_PAYLOAD_COT, frtsSysmemOffset); F(gsp_cot, frts, NVDM_PAYLOAD_COT, frtsVidmemOffset); F(gsp_cot, frts_size, NVDM_PAYLOAD_COT, frtsVidmemSize);
F(gsp_cot, hash, NVDM_PAYLOAD_COT, hash384); F(gsp_cot, key, NVDM_PAYLOAD_COT, publicKey); F(gsp_cot, sig, NVDM_PAYLOAD_COT, signature); F(gsp_cot, args, NVDM_PAYLOAD_COT, gspBootArgsSysmemOffset);
V(NVDM_COT, NVDM_TYPE_COT); V(NVDM_RESPONSE, NVDM_TYPE_FSP_RESPONSE);

SIZE(gsp_region, LibosMemoryRegionInitArgument);
F(gsp_region, id, LibosMemoryRegionInitArgument, id8); F(gsp_region, at, LibosMemoryRegionInitArgument, pa); F(gsp_region, size, LibosMemoryRegionInitArgument, size);
F(gsp_region, kind, LibosMemoryRegionInitArgument, kind); F(gsp_region, loc, LibosMemoryRegionInitArgument, loc);
V(1, LIBOS_MEMORY_REGION_CONTIGUOUS); V(1, LIBOS_MEMORY_REGION_LOC_SYSMEM);
SIZE(gsp_rm_args, GSP_ARGUMENTS_CACHED);
F(gsp_rm_args, pages, GSP_ARGUMENTS_CACHED, messageQueueInitArguments.sharedMemPhysAddr); F(gsp_rm_args, npages, GSP_ARGUMENTS_CACHED, messageQueueInitArguments.pageTableEntryCount);
F(gsp_rm_args, cmd_at, GSP_ARGUMENTS_CACHED, messageQueueInitArguments.cmdQueueOffset); F(gsp_rm_args, stat_at, GSP_ARGUMENTS_CACHED, messageQueueInitArguments.statQueueOffset);
F(gsp_rm_args, instance, GSP_ARGUMENTS_CACHED, gpuInstance); F(gsp_rm_args, dmem_stack, GSP_ARGUMENTS_CACHED, bDmemStack);
SIZE(gsp_ucode, RM_RISCV_UCODE_DESC);
F(gsp_ucode, app, RM_RISCV_UCODE_DESC, appVersion); F(gsp_ucode, manifest, RM_RISCV_UCODE_DESC, manifestOffset); F(gsp_ucode, data, RM_RISCV_UCODE_DESC, monitorDataOffset); F(gsp_ucode, code, RM_RISCV_UCODE_DESC, monitorCodeOffset);

SIZE(gsp_queue, msgqTxHeader);
F(gsp_queue, version, msgqTxHeader, version); F(gsp_queue, size, msgqTxHeader, size); F(gsp_queue, msg_size, msgqTxHeader, msgSize); F(gsp_queue, msg_count, msgqTxHeader, msgCount);
F(gsp_queue, write, msgqTxHeader, writePtr); F(gsp_queue, flags, msgqTxHeader, flags); F(gsp_queue, rx_at, msgqTxHeader, rxHdrOff); F(gsp_queue, entry_at, msgqTxHeader, entryOff);
V(sizeof(struct gsp_elem), __builtin_offsetof(GSP_MSG_QUEUE_ELEMENT, rpc));
F(gsp_elem, sum, GSP_MSG_QUEUE_ELEMENT, checkSum); F(gsp_elem, seq, GSP_MSG_QUEUE_ELEMENT, seqNum); F(gsp_elem, count, GSP_MSG_QUEUE_ELEMENT, elemCount);
SIZE(gsp_rpc, rpc_message_header_v);
F(gsp_rpc, version, rpc_message_header_v, header_version); F(gsp_rpc, sig, rpc_message_header_v, signature); F(gsp_rpc, length, rpc_message_header_v, length); F(gsp_rpc, fn, rpc_message_header_v, function);
F(gsp_rpc, result, rpc_message_header_v, rpc_result); F(gsp_rpc, result2, rpc_message_header_v, rpc_result_private); F(gsp_rpc, seq, rpc_message_header_v, sequence);
V(GSP_RPC_SIG, NV_VGPU_MSG_SIGNATURE_VALID); V(GSP_RPC_PENDING, NV_VGPU_MSG_RESULT_RPC_PENDING);
V(RPC_FREE, NV_VGPU_MSG_FUNCTION_FREE); V(RPC_UNLOADING, NV_VGPU_MSG_FUNCTION_UNLOADING_GUEST_DRIVER); V(RPC_STATIC_INFO, NV_VGPU_MSG_FUNCTION_GET_GSP_STATIC_INFO);
V(RPC_CONTINUED, NV_VGPU_MSG_FUNCTION_CONTINUATION_RECORD); V(RPC_SYSTEM_INFO, NV_VGPU_MSG_FUNCTION_GSP_SET_SYSTEM_INFO); V(RPC_REGISTRY, NV_VGPU_MSG_FUNCTION_SET_REGISTRY);
V(RPC_CONTROL, NV_VGPU_MSG_FUNCTION_GSP_RM_CONTROL); V(RPC_ALLOC, NV_VGPU_MSG_FUNCTION_GSP_RM_ALLOC);
V(EV_INIT_DONE, NV_VGPU_MSG_EVENT_GSP_INIT_DONE); V(EV_CPU_SEQUENCER, NV_VGPU_MSG_EVENT_GSP_RUN_CPU_SEQUENCER); V(EV_MMU_FAULT, NV_VGPU_MSG_EVENT_MMU_FAULT_QUEUED); V(EV_ERROR_LOG, NV_VGPU_MSG_EVENT_OS_ERROR_LOG);

V(SYSTEM_SIZE, sizeof(GspSystemInfo)); /* (from the table in gsp.c) */
F(gsp_system, regs, GspSystemInfo, gpuPhysAddr); F(gsp_system, fb, GspSystemInfo, gpuPhysFbAddr); F(gsp_system, inst, GspSystemInfo, gpuPhysInstAddr); F(gsp_system, where, GspSystemInfo, nvDomainBusDeviceFunc);
F(gsp_system, max_user_va, GspSystemInfo, maxUserVa); F(gsp_system, mirror, GspSystemInfo, pciConfigMirrorBase); F(gsp_system, mirror_size, GspSystemInfo, pciConfigMirrorSize);
F(gsp_system, id, GspSystemInfo, PCIDeviceID); F(gsp_system, sub_id, GspSystemInfo, PCISubDeviceID); F(gsp_system, revision, GspSystemInfo, PCIRevisionID);
F(gsp_system, hypervisor, GspSystemInfo, hypervisorType); F(gsp_system, passthrough, GspSystemInfo, bIsPassthru); F(gsp_system, page_size, GspSystemInfo, hostPageSize);
SIZE(gsp_reg_table, PACKED_REGISTRY_TABLE); SIZE(gsp_reg_entry, PACKED_REGISTRY_ENTRY);
F(gsp_reg_table, n, PACKED_REGISTRY_TABLE, numEntries); F(gsp_reg_entry, name_at, PACKED_REGISTRY_ENTRY, nameOffset); F(gsp_reg_entry, type, PACKED_REGISTRY_ENTRY, type);
F(gsp_reg_entry, data, PACKED_REGISTRY_ENTRY, data); F(gsp_reg_entry, length, PACKED_REGISTRY_ENTRY, length); V(1, REGISTRY_TABLE_ENTRY_TYPE_DWORD);

SIZE(gsp_alloc, rpc_gsp_rm_alloc_v); SIZE(gsp_control, rpc_gsp_rm_control_v); SIZE(gsp_unload, rpc_unloading_guest_driver_v); SIZE(gsp_free, rpc_free_v);
F(gsp_alloc, client, rpc_gsp_rm_alloc_v, hClient); F(gsp_alloc, parent, rpc_gsp_rm_alloc_v, hParent); F(gsp_alloc, object, rpc_gsp_rm_alloc_v, hObject); F(gsp_alloc, cls, rpc_gsp_rm_alloc_v, hClass);
F(gsp_alloc, status, rpc_gsp_rm_alloc_v, status); F(gsp_alloc, size, rpc_gsp_rm_alloc_v, paramsSize); F(gsp_alloc, flags, rpc_gsp_rm_alloc_v, flags);
F(gsp_control, client, rpc_gsp_rm_control_v, hClient); F(gsp_control, object, rpc_gsp_rm_control_v, hObject); F(gsp_control, cmd, rpc_gsp_rm_control_v, cmd); F(gsp_control, status, rpc_gsp_rm_control_v, status);
F(gsp_control, size, rpc_gsp_rm_control_v, paramsSize); F(gsp_control, flags, rpc_gsp_rm_control_v, flags); F(gsp_unload, level, rpc_unloading_guest_driver_v, newLevel);
F(gsp_free, client, rpc_free_v, params.hRoot); F(gsp_free, parent, rpc_free_v, params.hObjectParent); F(gsp_free, object, rpc_free_v, params.hObjectOld); F(gsp_free, status, rpc_free_v, params.status);

SIZE(gsp_static, GspStaticConfigInfo); SIZE(gsp_fb_region, NV2080_CTRL_CMD_FB_GET_FB_REGION_FB_REGION_INFO);
F(gsp_static, nregions, GspStaticConfigInfo, fbRegionInfoParams.numFBRegions); F(gsp_static, region, GspStaticConfigInfo, fbRegionInfoParams.fbRegion); F(gsp_static, fb_length, GspStaticConfigInfo, fb_length);
F(gsp_static, bus_width, GspStaticConfigInfo, fb_bus_width); F(gsp_static, ram_type, GspStaticConfigInfo, fb_ram_type); F(gsp_static, l2_size, GspStaticConfigInfo, l2_cache_size); F(gsp_static, name, GspStaticConfigInfo, gpuNameString);
F(gsp_static, client, GspStaticConfigInfo, hInternalClient); F(gsp_static, device, GspStaticConfigInfo, hInternalDevice); F(gsp_static, subdevice, GspStaticConfigInfo, hInternalSubdevice);
F(gsp_fb_region, base, NV2080_CTRL_CMD_FB_GET_FB_REGION_FB_REGION_INFO, base); F(gsp_fb_region, limit, NV2080_CTRL_CMD_FB_GET_FB_REGION_FB_REGION_INFO, limit); F(gsp_fb_region, reserved, NV2080_CTRL_CMD_FB_GET_FB_REGION_FB_REGION_INFO, reserved);
F(gsp_fb_region, protected_, NV2080_CTRL_CMD_FB_GET_FB_REGION_FB_REGION_INFO, bProtected);
