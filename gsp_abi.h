/* gsp_abi.h - what a program and the card's firmware exchange in memory, for the firmware of NVIDIA's driver 570: the
   structures of its open-gpu-kernel-modules (MIT), by their names there, with the fields that nvrm uses named and the
   others as padding. tests/gsp_layout.sh compares them with NVIDIA's own headers. */
#ifndef GSP_ABI_H
#define GSP_ABI_H

typedef unsigned char gsp_u8;
typedef unsigned short gsp_u16;
typedef unsigned int gsp_u32;
typedef unsigned long long gsp_u64;

/* GspFwWprMeta: the firmware image's parts, and how much of the end of the card's memory it takes */
struct gsp_wpr {
    gsp_u64 magic, revision;
    gsp_u64 image, image_size;          /* sysmemAddrOfRadix3Elf: a list of a list of a list of its pages */
    gsp_u64 boot, boot_size;            /* the bootloader, in one piece */
    gsp_u64 boot_code, boot_data, boot_manifest; /* where in it */
    gsp_u64 sig, sig_size;
    gsp_u64 rsvd_start, small_heap_at, small_heap; /* nonWprHeapSize */
    gsp_u64 wpr_start, heap_at, heap;   /* gspFwHeapSize */
    gsp_u64 fw_at, boot_at, frts_at, frts_size, wpr_end, fb_size;
    gsp_u64 vga_at, vga_size;
    gsp_u64 rest[5];                    /* (bootCount, the partitions, the crash queue) */
    gsp_u8 partitions, flags, pad[2];
    gsp_u32 pmu_size;
    gsp_u64 verified;
};
#define GSP_WPR_MAGIC 0xdc3aae21371a60b3ull

/* GSP_FMC_BOOT_PARAMS: what the first program on the GSP (the "FMC", which the FSP starts) is told */
struct gsp_fmc_args {
    gsp_u32 regkeys, pad0;
    struct { gsp_u32 target, size; gsp_u64 at, carveout; gsp_u32 carveout_size; gsp_u8 is_rm, pad[3]; } wpr; /* bootGspRmParams */
    struct { gsp_u32 target, pad; gsp_u64 at; } libos;                                                        /* gspRmParams */
    gsp_u64 spdm[3];
};
enum { GSP_COHERENT = 1 };              /* GSP_DMA_TARGET_COHERENT_SYSTEM */

/* NVDM_PAYLOAD_COT, "chain of trust": the message that has the FSP check and start the FMC. It is packed, and so the
   addresses are halves here. */
struct gsp_cot {
    gsp_u16 version, size;
    gsp_u32 fmc[2], frts_sys[2], frts_sys_size, frts[2], frts_size;
    gsp_u8 hash[48], key[384], sig[384];
    gsp_u32 args[2];
};
enum { NVDM_COT = 0x14, NVDM_RESPONSE = 0x15 };

/* LibosMemoryRegionInitArgument: memory by its name, for the GSP's operating system */
struct gsp_region {
    gsp_u64 id, at, size;
    gsp_u8 kind, loc, pad[6];
};
/* GSP_ARGUMENTS_CACHED: the region RMARGS */
struct gsp_rm_args {
    gsp_u64 pages; gsp_u32 npages, pad0; gsp_u64 cmd_at, stat_at; /* MESSAGE_QUEUE_INIT_ARGUMENTS */
    gsp_u32 resume[3], instance;
    gsp_u8 dmem_stack, pad1[7];
    gsp_u64 profiler[2];
};
/* RM_RISCV_UCODE_DESC, at the bootloader file's start behind its nvfw_bin_hdr */
struct gsp_bin { gsp_u32 magic, version, size, desc_at, data_at, data_size; };
struct gsp_ucode { gsp_u32 version, w1[6], app, manifest, manifest_size, data, data_size, code, code_size, w2[7]; };

/* the queues: msgqTxHeader, GSP_MSG_QUEUE_ELEMENT without its rpc, and that: rpc_message_header_v */
struct gsp_queue { gsp_u32 version, size, msg_size, msg_count, write, flags, rx_at, entry_at; };
struct gsp_elem { gsp_u8 auth[32]; gsp_u32 sum, seq, count, pad; };
struct gsp_rpc { gsp_u32 version, sig, length, fn, result, result2, seq, spare; };
#define GSP_RPC_SIG 0x43505256u         /* "VRPC" */
#define GSP_RPC_PENDING 0xffffffffu

enum { /* NV_VGPU_MSG_FUNCTION_* */
    RPC_FREE = 10, RPC_UNLOADING = 47, RPC_STATIC_INFO = 65, RPC_CONTINUED = 71, RPC_SYSTEM_INFO = 72, RPC_REGISTRY = 73,
    RPC_CONTROL = 76, RPC_ALLOC = 103,
    /* NV_VGPU_MSG_EVENT_* */
    EV_INIT_DONE = 0x1001, EV_CPU_SEQUENCER = 0x1002, EV_MMU_FAULT = 0x1005, EV_ERROR_LOG = 0x1006
};

/* GspSystemInfo: 928 bytes for 570.144, 936 for 570.190 */
struct gsp_system {
    gsp_u64 regs, fb, inst, io, where;  /* where the BARs are, and the card: domain << 32 | bus << 8 | device */
    gsp_u64 w1[4], max_user_va;
    gsp_u32 mirror, mirror_size, id, sub_id, revision;
    gsp_u8 pad1[736];
    gsp_u32 hypervisor;
    gsp_u8 passthrough, pad2[79];
    gsp_u64 page_size;
    gsp_u8 pad3[8];
};
/* PACKED_REGISTRY_TABLE, PACKED_REGISTRY_ENTRY: settings by name */
struct gsp_reg_table { gsp_u32 size, n; };
struct gsp_reg_entry { gsp_u32 name_at; gsp_u8 type, pad[3]; gsp_u32 data, length; };

/* rpc_gsp_rm_alloc_v, rpc_gsp_rm_control_v; the object's own parameters follow. rpc_free_v. rpc_unloading_guest_driver_v */
struct gsp_alloc { gsp_u32 client, parent, object, cls, status, size, flags, pad; };
struct gsp_control { gsp_u32 client, object, cmd, status, size, flags; };
struct gsp_free { gsp_u32 client, parent, object, status; };
struct gsp_unload { gsp_u8 suspending, gc6, pad[2]; gsp_u32 level; };

/* GspStaticConfigInfo: what the GSP found out about the card */
struct gsp_fb_region { gsp_u64 base, limit, reserved; gsp_u32 performance; gsp_u8 compressed, iso, protected_, black[17]; };
struct gsp_static {
    gsp_u8 pad0[344];
    gsp_u32 nregions, pad1;
    struct gsp_fb_region region[16];    /* which parts of its memory there are for others */
    gsp_u8 pad2[104];
    gsp_u64 fb_length, fbio_mask;
    gsp_u32 bus_width, ram_type;
    gsp_u64 fbp_mask;
    gsp_u32 l2_size;
    char name[64];
    gsp_u8 pad3[276];
    gsp_u32 client, device, subdevice;  /* the GSP's own objects */
    gsp_u8 pad4[44];
};
#endif
