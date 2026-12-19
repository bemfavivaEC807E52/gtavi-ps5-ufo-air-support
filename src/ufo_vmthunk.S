/* SPDX-License-Identifier: GPL-3.0-only
 * ufo_vmthunk.S - Execute-only script-thread helper for FruitBasket phone_code_alloc.
 *
 * Strictly zero RIP-relative data references (code space is execute-only on PS5).
 * Invoked via FruitBasket phone_native(thunk_va, args, argc, ret, flags):
 *   rdi = scrNativeCallContext* { uint64_t *args; uint64_t *ret; uint32_t argc; ... }
 *
 * Ops (ctx->args[0]):
 *   1 = OP_NEARBY(handler_va, inner_argc, ped_lo, ped_hi, scratch_va, arg3)
 *       Calls GET_PED_NEARBY_VEHICLES (3 args) or GET_PED_NEARBY_PEDS (4 args),
 *       immediately reads the 0x28-byte VM array header into scratch+0x140 and up
 *       to 32 x 16-byte GUIDs into scratch+0x180 on the live script thread.
 *       ret[0] = array_ptr; ret[1] = (1<<32)|count on valid header, else 2 (bad hdr) or 0 (null).
 *
 *   2 = OP_SPAWN(handler_va, model64, pos_xy, pos_z, scratch_va)
 *       Walks the active script call frame identically to G032DB9AF..G032DB9D2,
 *       locates Native (0x48391B87) in the frame program's import table, verifies
 *       the 0x5A3 TaskType descriptor, and calls CREATE_OBJECT_NO_OFFSET with the
 *       exact frame-local type key (import.first + 0x5A3).
 *       Writes [desc_ptr, type_key|(prog_hash<<32)] to scratch+0x110.
 *       ret[0] = task_ptr (0 on error); ret[1] = (1<<32)|type_key on ok, else err code.
 *
 *   3 = OP_READ_VM(src_va, dst_va, len)
 *       Copies len (1..256) bytes from src_va (including 0xf000xxxxxx VM heap) to dst_va.
 *       ret[0] = 1 on ok, 0 on bad args.
 *
 *   4 = OP_CREATE_SCENE(handler_va, scene_key, dst_va)
 *       Calls CREATE_ANIM_SCENE(scene_key, 0, 0, 0, 1) and immediately copies the
 *       24-byte VM wrapper into dst_va on the script thread.
 *       ret[0] = wrapper_ptr (0 on error); ret[1] = 1 if copied, 0 otherwise.
 *
 *   5 = OP_BATCH(records_va, count)
 *       Runs count (1..48) verified native handlers back to back on the live script
 *       thread, one phone_native round trip for the whole list. Each 0xA0-byte record
 *       (16-byte aligned, inside the private "ufo.batch" area or the scratch page) is
 *         +0x00 handler VA   +0x08 argc (0..14)   +0x0C chain   +0x10 args[14]
 *         +0x80 ret[3] (zeroed before the call)   +0x98 done (set to 1 after it)
 *       chain != 0: args[0] = ret[0] of the previous record (never the first record),
 *       so a handle returned by one native feeds the next in the same frame.
 *       The list stops at the first record with a bad handler, argc or chain.
 *       ret[0] = records executed; ret[1] = 1 if all count records ran.
 *
 *   (6 = OP_CTX, removed in v6: the context's +08/+18/+20 fields name the script that is
 *       running at that moment and read as 0 from outside a script; OP_CHASE reads them on
 *       the thread.)
 *
 *   7 = OP_PHONE_LATCH(pc, pc_desc, sm, sm_desc)
 *       pc = the story thread's phone controller (Shared Global_5540 -> +0xB8) and sm its
 *       hand-prop state machine, both resolved and type-checked by ufo_natives.c with
 *       fault-safe reads. On the script thread: if both objects still carry those
 *       descriptors, the state is 4 (open) and the controller's latch +0xB8, put-away +0x52
 *       and lock +0x10 are 0, set the close latch u8 [pc+0xB8] = 1 (what the game's own
 *       goal-context interrupt callback func_3D7F6B does; the next controller update runs the
 *       canonical put-away). ret[0] = pc and ret[1] = 2 once written; 0x200 bad objects,
 *       0x209 not closable now.
 *
 *   8 = OP_CHASE(scratch_va, count)
 *       Runs count (1..20) 16-byte records at scratch+0x3C0 on the script thread:
 *         +0x00 add (u64)   +0x08 from (u16)   +0x0A len (u16)   +0x0C dst (u16)
 *       base = 0 (from 0xFFFF), this thread's VM context [fs:0 - 0x180] (from 0xFFFE) or the
 *       u64 at scratch+from; a context or slot base must be 8-aligned in [0x400000, 2^47).
 *       len 1..256 copies base+add -> scratch+dst, len 0 stores base+add there, len 0xFFFF
 *       (slot base only) requires u64 [scratch+from] == add. Source in [0x400000, 2^47),
 *       dst+len <= 4088. Stops at the first record that fails: ret[0] = records run,
 *       ret[1] = 1 if all ran.
 *
 *   9 = OP_VL_FLUSH(task_va, mgr_va)
 *       The managed lights' engine task G06785190 (ufo_natives.c checked its bytes): no
 *       argument, returns a bool, reads the manager H = [mgr_va] itself without a null check.
 *       Here first: mgr_va 8-aligned user, H 8-aligned user, H+0 != 2 (photo mode runs its own
 *       task: never alongside it). ret[0] = its al, ret[1] = 1 once it ran; 0x200 no manager,
 *       0x202 photo mode.
 *
 *  10 = OP_VL_MOVE(task_va, mgr_va, pool_va, handle, live, at_lo, at_hi)
 *       The carrier H+48 moved, then G06785190, in this one call (ufo_natives.h UFO_VL_POOL).
 *       The OP_VL_FLUSH checks (0x200, 0x202), then: H+48 == handle, live in the pool [pool_va]
 *       exactly as the task looks it up (every mask bit set in flags[idx], flags & 7FE0000 ==
 *       handle & FFFE0000, base != 0), else 0x203; no deferred entry (H+3C == 0), rows <= 64,
 *       exactly live rows not deleted, else 0x205; each of them dirty (+80 == 1 or
 *       +81 != 0: the task rebuilds its S around the new origin) and at least one with +80 == 1 (the
 *       task then re-encodes +70 and runs the carrier's world update), else 0x206. Only then the
 *       16 bytes at_lo:at_hi go to entity+70 in one store (the task's own vmovups) and the task
 *       runs. ret[0] = its al, ret[1] = 1; nothing is written on any refusal.
 */
.intel_syntax noprefix
.text
.global ufo_vmthunk_entry

.equ S_ARRAY,   0x40
.equ S_VM_AUX,  0x110
.equ S_VM_HDR,  0x140
.equ S_VM_DATA, 0x180
.equ S_CHASE,   0x3C0

/* Stack layout after prologue (entry rsp % 16 == 8 per SysV AMD64 ABI):
 *   push rbp; mov rbp, rsp            -> rsp % 16 == 0, rbp % 16 == 0
 *   push rbx, r12, r13, r14, r15      -> 5 pushes (40 B) -> rsp = rbp - 40 (rsp % 16 == 8)
 *   sub rsp, 0x108; and rsp, -16      -> rsp <= rbp - 0x130, guaranteed rsp % 16 == 0 before EVERY call!
 *   epilogue restores rsp via lea rsp, [rbp - 40].
 *   [rsp + 0x00 .. 0x2F] = inner scrNativeCallContext (48 bytes)
 *   [rsp + 0x30 .. 0x8F] = inner args[12] (96 bytes)
 *   [rsp + 0x90 .. 0xA7] = inner ret[3] (24 bytes)
 */
ufo_vmthunk_entry:
    push rbp
    mov rbp, rsp
    push rbx
    push r12
    push r13
    push r14
    push r15
    sub rsp, 0x108
    and rsp, -16
    cld

    mov rbx, rdi                    /* rbx = outer ctx */
    mov r12, [rbx + 0]              /* r12 = outer args */
    mov r13, [rbx + 8]              /* r13 = outer ret */
    mov eax, [rbx + 16]             /* eax = outer argc */
    test eax, eax
    jle .done

    mov rcx, [r12 + 0]              /* op */
    cmp rcx, 1
    je .op_nearby
    cmp rcx, 2
    je .op_spawn
    cmp rcx, 3
    je .op_read_vm
    cmp rcx, 4
    je .op_create_scene
    cmp rcx, 5
    je .op_batch
    cmp rcx, 7
    je .op_latch
    cmp rcx, 8
    je .op_chase
    cmp rcx, 9
    je .op_vl
    cmp rcx, 10
    je .op_vl
    jmp .done

/* ---------------- OP 1: OP_NEARBY ---------------- */
.op_nearby:
    cmp eax, 7
    jl .done
    mov r14, [r12 + 40]             /* r14 = scratch_va */
    mov r15, [r12 + 8]              /* r15 = handler_va */
    mov edx, [r12 + 16]             /* edx = inner_argc (3 or 4) */

    /* Zero *(uint64_t*)(scratch + S_ARRAY) */
    mov qword ptr [r14 + S_ARRAY], 0

    /* Build inner_args[0..3] */
    mov rax, [r12 + 24]             /* ped.lo */
    mov [rsp + 0x30], rax
    mov rax, [r12 + 32]             /* ped.hi */
    mov [rsp + 0x38], rax
    lea rax, [r14 + S_ARRAY]        /* &slot */
    mov [rsp + 0x40], rax
    mov rax, [r12 + 48]             /* arg3 (exclude flags for PEDS) */
    mov [rsp + 0x48], rax

    /* Zero inner_ret[0..2] */
    xor eax, eax
    mov [rsp + 0x90], rax
    mov [rsp + 0x98], rax
    mov [rsp + 0xA0], rax

    /* Build inner scrNativeCallContext at [rsp+0] */
    lea rax, [rsp + 0x30]
    mov [rsp + 0x00], rax
    lea rax, [rsp + 0x90]
    mov [rsp + 0x08], rax
    mov [rsp + 0x10], edx
    xor eax, eax
    mov [rsp + 0x14], eax
    mov [rsp + 0x18], rax
    mov [rsp + 0x20], rax
    mov [rsp + 0x28], rax

    lea rdi, [rsp + 0x00]
    call r15

    /* Read returned array pointer from scratch + S_ARRAY */
    mov rsi, [r14 + S_ARRAY]
    mov [r13 + 0], rsi              /* ret[0] = ptr */
    mov qword ptr [r13 + 8], 0      /* ret[1] = 0 */

    mov rax, 0x400000
    cmp rsi, rax
    jb .done
    test sil, 7
    jnz .done

    /* Copy 0x28-byte Header from ptr -> scratch + S_VM_HDR */
    cld
    lea rdi, [r14 + S_VM_HDR]
    mov rcx, 5                      /* 5 qwords = 40 bytes */
    mov r8, rsi                     /* save ptr in r8 */
    rep movsq

    /* Validate header fields at scratch + S_VM_HDR:
     * +0x00 type == 0x0eb6c690
     * +0x08 count (u32), +0x0C capacity (u32), +0x10 stride (u32 == 16), +0x14 flags (bit 0 == 0)
     * +0x18 layout (u64), +0x20 element == 0x0eb6c718
     */
    mov qword ptr [r13 + 8], 2      /* default: bad header */
    mov rax, 0x0eb6c690
    cmp [r14 + S_VM_HDR + 0x00], rax
    jne .done
    mov rax, 0x0eb6c718
    cmp [r14 + S_VM_HDR + 0x20], rax
    jne .done
    cmp dword ptr [r14 + S_VM_HDR + 0x10], 16
    jne .done
    test dword ptr [r14 + S_VM_HDR + 0x14], 1
    jnz .done
    mov eax, [r14 + S_VM_HDR + 0x08] /* count */
    mov edx, [r14 + S_VM_HDR + 0x0C] /* capacity */
    cmp eax, edx
    ja .done

    /* Clamp count to 32 */
    cmp eax, 32
    jbe .near_copy
    mov eax, 32
.near_copy:
    mov r9d, eax                    /* r9d = clamped count */
    test eax, eax
    jz .near_ok
    lea rsi, [r8 + 0x28]            /* src = ptr + 0x28 */
    lea rdi, [r14 + S_VM_DATA]      /* dst = scratch + S_VM_DATA */
    mov ecx, eax
    shl ecx, 1                      /* count * 2 qwords = count * 16 bytes */
    rep movsq
.near_ok:
    mov rax, 0x100000000
    or rax, r9
    mov [r13 + 8], rax              /* ret[1] = (1<<32) | count */
    jmp .done

/* ---------------- OP 2: OP_SPAWN ---------------- */
.op_spawn:
    cmp eax, 6
    jl .done
    mov r14, [r12 + 40]             /* r14 = scratch_va */
    mov r15, [r12 + 8]              /* r15 = handler_va (U_CREATE) */
    mov qword ptr [r13 + 0], 0
    mov qword ptr [r13 + 8], 0
    mov qword ptr [r14 + S_VM_AUX], 0
    mov qword ptr [r14 + S_VM_AUX + 8], 0

    /* Walk active script frame exactly as G032DB9AF..G032DB9D2 */
    mov rax, qword ptr fs:[0]
    mov rax, [rax - 0x180]
    test rax, rax
    jz .spawn_err_ctx
    mov rax, [rax + 0x48]
    test rax, rax
    jz .spawn_err_ctx

    add rax, 0x38
    mov ecx, 32
.frame_loop:
    cmp qword ptr [rax - 0x20], 0
    lea rax, [rax - 0x38]
    jne .frame_found
    dec ecx
    jnz .frame_loop
    mov qword ptr [r13 + 8], 0x101  /* no active frame */
    jmp .done

.spawn_err_ctx:
    mov qword ptr [r13 + 8], 0x100  /* no script ctx/frame */
    jmp .done

.frame_found:
    mov r8, [rax + 0x08]            /* r8 = prog */
    mov rdx, 0x400000
    cmp r8, rdx
    jb .spawn_err_prog
    mov r9d, [r8 + 0x10]            /* r9d = prog_hash */
    mov ecx, [r8 + 0x144]           /* ecx = imports count */
    mov r10, [r8 + 0x148]           /* r10 = import_table */
    cmp r10, rdx
    jb .spawn_err_prog
    test ecx, ecx
    jz .spawn_err_prog
    cmp ecx, 128
    ja .spawn_err_prog

    /* Scan imports[0..ecx-1] for Native (0x48391B87) */
    xor edi, edi                    /* j = 0 */
.imp_loop:
    mov eax, r9d                    /* j==0 uses prog_hash */
    test edi, edi
    jz .imp_chk
    mov eax, [r10 + 0x08]           /* imp.hash */
.imp_chk:
    cmp eax, 0x48391B87
    je .imp_found
    add r10, 0x18
    inc edi
    cmp edi, ecx
    jb .imp_loop
    mov qword ptr [r13 + 8], 0x103  /* Native import not found */
    jmp .done

.spawn_err_prog:
    mov qword ptr [r13 + 8], 0x102  /* invalid prog/imports */
    jmp .done

.imp_found:
    mov eax, [r10 + 0x10]           /* first */
    mov edx, [r10 + 0x14]           /* end */
    cmp edx, eax
    jbe .spawn_err_rng
    sub edx, eax
    cmp edx, 0x5A3
    jbe .spawn_err_rng

    mov r11, [r10 + 0x00]           /* mod = imp.program */
    mov rdx, 0x400000
    cmp r11, rdx
    jb .spawn_err_rng
    cmp dword ptr [r11 + 0x10], 0x48391B87
    jne .spawn_err_rng
    cmp dword ptr [r11 + 0x2C], 0x5A3
    jbe .spawn_err_rng
    mov rsi, [r11 + 0x30]           /* native.type_table */
    cmp rsi, rdx
    jb .spawn_err_rng

    /* desc = type_table + 0x5A3 * 0x88 (0x2FE98) */
    add rsi, 0x2FE98
    mov rdx, 0x3025
    cmp [rsi + 0x08], rdx           /* layout */
    jne .spawn_err_desc
    movabs rdx, 0x5A67CA801EB43EC7
    cmp [rsi + 0x10], rdx           /* hash */
    jne .spawn_err_desc
    cmp dword ptr [rsi + 0x18], 0xB03D98FD /* key */
    jne .spawn_err_desc
    cmp dword ptr [rsi + 0x70], 0x00030020 /* size_align */
    jne .spawn_err_desc
    test dword ptr [rsi + 0x6C], 0x80000000 /* flags */
    jnz .spawn_err_desc

    /* Verified! type_key = first + 0x5A3 */
    add eax, 0x5A3
    mov [r14 + S_VM_AUX], rsi       /* save verified desc_ptr */
    mov rdx, r9
    shl rdx, 32
    or rdx, rax
    mov [r14 + S_VM_AUX + 8], rdx   /* save (prog_hash<<32)|type_key */

    /* Build 11-slot inner_args for CREATE_OBJECT_NO_OFFSET */
    mov rdx, [r12 + 16]             /* model64 */
    mov [rsp + 0x30], rdx
    mov rdx, [r12 + 24]             /* pos_xy */
    mov [rsp + 0x38], rdx
    mov rdx, [r12 + 32]             /* pos_z */
    mov [rsp + 0x40], rdx
    xor edx, edx
    mov [rsp + 0x48], rdx           /* 0 */
    mov [rsp + 0x50], rdx           /* 0 */
    mov [rsp + 0x58], rdx           /* 0 */
    mov [rsp + 0x60], rdx           /* 0 */
    mov [rsp + 0x68], rdx           /* 0 */
    mov [rsp + 0x70], rdx           /* 0 */
    mov [rsp + 0x78], rdx           /* 0 */
    mov [rsp + 0x80], rax           /* type_key */

    mov [rsp + 0x90], rdx           /* inner_ret[0..2] = 0 */
    mov [rsp + 0x98], rdx
    mov [rsp + 0xA0], rdx

    /* Build inner ctx */
    lea rcx, [rsp + 0x30]
    mov [rsp + 0x00], rcx
    lea rcx, [rsp + 0x90]
    mov [rsp + 0x08], rcx
    mov dword ptr [rsp + 0x10], 11
    mov dword ptr [rsp + 0x14], 0
    mov [rsp + 0x18], rdx
    mov [rsp + 0x20], rdx
    mov [rsp + 0x28], rdx

    mov r12, rax                    /* r12 is callee-saved & no longer needed */
    lea rdi, [rsp + 0x00]
    call r15

    mov rax, [rsp + 0x90]           /* task_ptr */
    mov [r13 + 0], rax
    mov rdx, 0x100000000
    or rdx, r12
    mov [r13 + 8], rdx              /* ret[1] = (1<<32) | type_key */
    jmp .done

.spawn_err_rng:
    mov qword ptr [r13 + 8], 0x104
    jmp .done
.spawn_err_desc:
    mov qword ptr [r13 + 8], 0x105
    jmp .done

/* ---------------- OP 3: OP_READ_VM ---------------- */
.op_read_vm:
    cmp eax, 4
    jl .done
    mov qword ptr [r13 + 0], 0
    mov rsi, [r12 + 8]              /* src_va */
    mov rdi, [r12 + 16]             /* dst_va */
    mov rcx, [r12 + 24]             /* len */
    mov rdx, 0x400000
    cmp rsi, rdx
    jb .done
    cmp rdi, rdx
    jb .done
    test rcx, rcx
    jz .done
    cmp rcx, 256
    ja .done
    rep movsb
    mov qword ptr [r13 + 0], 1
    jmp .done

/* ---------------- OP 4: OP_CREATE_SCENE ---------------- */
.op_create_scene:
    cmp eax, 4
    jl .done
    mov r15, [r12 + 8]              /* handler_va (U_SCENE) */
    mov r14, [r12 + 24]             /* dst_va (scratch + S_SCENE7/16) */
    mov qword ptr [r13 + 0], 0
    mov qword ptr [r13 + 8], 0

    /* Build 5-slot inner_args: (scene_key, 0, 0, 0, 1) */
    mov rax, [r12 + 16]
    mov [rsp + 0x30], rax
    xor eax, eax
    mov [rsp + 0x38], rax
    mov [rsp + 0x40], rax
    mov [rsp + 0x48], rax
    mov qword ptr [rsp + 0x50], 1

    mov [rsp + 0x90], rax
    mov [rsp + 0x98], rax
    mov [rsp + 0xA0], rax

    lea rcx, [rsp + 0x30]
    mov [rsp + 0x00], rcx
    lea rcx, [rsp + 0x90]
    mov [rsp + 0x08], rcx
    mov dword ptr [rsp + 0x10], 5
    mov dword ptr [rsp + 0x14], 0
    mov [rsp + 0x18], rax
    mov [rsp + 0x20], rax
    mov [rsp + 0x28], rax

    lea rdi, [rsp + 0x00]
    call r15

    mov rsi, [rsp + 0x90]           /* wrapper_ptr */
    mov [r13 + 0], rsi
    mov rdx, 0x400000
    cmp rsi, rdx
    jb .done
    test sil, 7
    jnz .done
    cld
    mov rdi, r14
    mov rcx, 3                      /* 3 qwords = 24 bytes */
    rep movsq
    mov qword ptr [r13 + 8], 1
    jmp .done

/* ---------------- OP 5: OP_BATCH ---------------- */
.op_batch:
    cmp eax, 3
    jl .done
    mov qword ptr [r13 + 0], 0
    mov qword ptr [r13 + 8], 0
    mov r14, [r12 + 8]              /* r14 = first record */
    mov r15, [r12 + 16]             /* r15 = records left */
    mov rdx, 0x400000
    cmp r14, rdx
    jb .done
    test r14b, 15
    jnz .done
    test r15, r15
    jz .done
    cmp r15, 48
    ja .done
.batch_loop:
    mov rax, [r14 + 0x00]           /* handler */
    mov rdx, 0x400000
    cmp rax, rdx
    jb .done
    mov ecx, [r14 + 0x08]           /* argc */
    cmp ecx, 14
    ja .done
    mov edx, [r14 + 0x0C]           /* chain */
    test edx, edx
    jz .batch_call
    cmp r14, [r12 + 8]              /* the first record has no predecessor */
    je .done
    test ecx, ecx
    jz .done
    mov rdx, [r14 - 0xA0 + 0x80]    /* previous record's ret[0] */
    mov [r14 + 0x10], rdx           /* -> this record's args[0] */
.batch_call:
    xor edx, edx
    mov [r14 + 0x80], rdx
    mov [r14 + 0x88], rdx
    mov [r14 + 0x90], rdx
    mov [r14 + 0x98], rdx
    lea rdx, [r14 + 0x10]
    mov [rsp + 0x00], rdx           /* ctx.args */
    lea rdx, [r14 + 0x80]
    mov [rsp + 0x08], rdx           /* ctx.ret */
    mov [rsp + 0x10], ecx           /* ctx.argc */
    xor edx, edx
    mov [rsp + 0x14], edx
    mov [rsp + 0x18], rdx
    mov [rsp + 0x20], rdx
    mov [rsp + 0x28], rdx
    lea rdi, [rsp + 0x00]
    call rax
    mov qword ptr [r14 + 0x98], 1
    inc qword ptr [r13 + 0]
    add r14, 0xA0
    dec r15
    jnz .batch_loop
    mov qword ptr [r13 + 8], 1
    jmp .done

/* ---------------- OP 7: OP_PHONE_LATCH ---------------- */
.op_latch:
    cmp eax, 5
    jl .done
    mov qword ptr [r13 + 0], 0
    mov qword ptr [r13 + 8], 0x200
    mov rdi, [r12 + 8]              /* phone controller (checked by ufo_natives.c) */
    mov rsi, [r12 + 24]             /* its state machine */
    mov rdx, 0x400000
    cmp rdi, rdx
    jb .done
    cmp rsi, rdx
    jb .done
    mov rax, [r12 + 16]
    cmp [rdi], rax                  /* still the same objects: descriptors unchanged */
    jne .done
    mov rax, [r12 + 32]
    cmp [rsi], rax
    jne .done
    mov qword ptr [r13 + 8], 0x209
    cmp byte ptr [rsi + 0x28], 4    /* open */
    jne .done
    cmp byte ptr [rdi + 0xB8], 0    /* latch clear */
    jne .done
    cmp byte ptr [rdi + 0x52], 0    /* not already putting away */
    jne .done
    cmp byte ptr [rdi + 0x10], 0    /* not locked */
    jne .done
    mov byte ptr [rdi + 0xB8], 1
    mov [r13 + 0], rdi
    mov qword ptr [r13 + 8], 2
    jmp .done

/* ---------------- OP 8: OP_CHASE ---------------- */
.op_chase:
    cmp eax, 3
    jl .done
    mov r14, [r12 + 8]              /* scratch_va */
    mov r15, [r12 + 16]             /* record count */
    xor r9d, r9d                    /* records run */
    mov [r13 + 0], r9
    mov [r13 + 8], r9
    mov rdx, 0x400000
    cmp r14, rdx
    jb .done
    test r15, r15
    jz .done
    cmp r15, 20
    ja .done
    lea r8, [r14 + S_CHASE]
.chase_loop:
    cmp r9, r15
    jae .chase_ok
    mov rsi, [r8]                   /* add, or the expected value */
    movzx eax, word ptr [r8 + 8]    /* from */
    movzx ecx, word ptr [r8 + 10]   /* len */
    movzx edi, word ptr [r8 + 12]   /* dst */
    cmp eax, 0xFFFF
    je .chase_src                   /* absolute */
    cmp eax, 0xFFFE
    jne .chase_slot
    mov r10, qword ptr fs:[0]
    mov r10, [r10 - 0x180]
    jmp .chase_base
.chase_slot:
    cmp eax, 4096 - 8
    ja .chase_end
    mov r10, [r14 + rax]
    cmp ecx, 0xFFFF
    jne .chase_base
    cmp r10, rsi                    /* compare record */
    jne .chase_end
    jmp .chase_next
.chase_base:
    test r10b, 7
    jnz .chase_end
    cmp r10, rdx
    jb .chase_end
    mov r11, r10
    shr r11, 47
    jnz .chase_end
    add rsi, r10
.chase_src:
    cmp rsi, rdx
    jb .chase_end
    mov r11, rsi
    shr r11, 47
    jnz .chase_end
    cmp ecx, 256
    ja .chase_end
    lea r11, [rdi + rcx]
    cmp r11, 4096 - 8
    ja .chase_end
    add rdi, r14
    test ecx, ecx
    jnz .chase_copy
    mov [rdi], rsi                  /* len 0: the address itself */
    jmp .chase_next
.chase_copy:
    rep movsb
.chase_next:
    add r8, 16
    inc r9
    jmp .chase_loop
.chase_ok:
    mov qword ptr [r13 + 8], 1
.chase_end:
    mov [r13 + 0], r9
    jmp .done

/* ---------------- OP 9 / OP 10: OP_VL_FLUSH / OP_VL_MOVE ---------------- */
/* One path: the manager checks of both, then OP 10's carrier and rows checks and its store, then
 * the task. r11d holds the status a refusal reports (0x200, 0x202, 0x203, 0x205, 0x206); a refusal
 * leaves through .vl_out or .vl_end (the same two stores, placed for short jumps). */
.vl_out:
    mov [r13 + 8], r11
    jmp .done
.op_vl:
    and qword ptr [r13 + 0], 0
    mov r11d, 0x200
    mov r10d, eax                   /* argc */
    cmp eax, 3
    jl .vl_out
    mov r15, [r12 + 8]              /* G06785190 */
    mov rsi, [r12 + 16]             /* the manager pointer's address */
    mov edx, 0x400000
    cmp r15, rdx
    jb .vl_out
    cmp rsi, rdx
    jb .vl_out
    test sil, 7
    jnz .vl_out
    mov r14, [rsi]                  /* H */
    cmp r14, rdx
    jb .vl_out
    test r14b, 7
    jnz .vl_out
    mov rax, r14
    shr rax, 47
    jnz .vl_out
    add r11d, 2                     /* 0x202: photo mode runs its own task, never alongside it */
    cmp dword ptr [r14], 2
    je .vl_out
    cmp ecx, 9
    je .vl_call
    /* OP 10, the carrier: the handle read, live in its pool as G06785190 067851B5..067851FE
     * looks it up (every mask bit set in its flags, the generation), base != 0 */
    inc r11d                        /* 0x203 */
    cmp r10d, 8
    jl .vl_out
    mov ecx, [r14 + 0x48]
    cmp rcx, [r12 + 32]
    jne .vl_mid
    mov r8d, ecx
    and r8d, 0x1ffff                /* index */
    cmp r8d, 0x1ffff
    je .vl_mid
    mov rsi, [r12 + 24]             /* the pool pointer's address (UFO_VL_POOL) */
    mov rsi, [rsi]                  /* the pool */
    cmp rsi, rdx
    jb .vl_mid
    mov rdi, [rsi + 0x20]           /* its flags */
    cmp rdi, rdx
    jb .vl_mid
    mov edi, [rdi + r8*4]           /* flags[index] */
    mov r9d, edi
    not r9d
    test r9d, [rsi + 0x28]          /* a mask bit clear: a free slot */
    jnz .vl_mid
    and edi, 0x7fe0000
    and ecx, 0xfffe0000
    cmp edi, ecx                    /* another generation */
    jne .vl_mid
    mov r10, [rsi]                  /* base */
    cmp r10, rdx
    jb .vl_mid
    imul r8d, [rsi + 8]             /* index * stride, 32-bit as the task */
    add r10, r8                     /* the carrier */
    jmp 6f
.vl_mid:
    mov [r13 + 8], r11
    jmp .done
6:
    /* the rows: no deferred entry, rows <= 64, exactly live not deleted,
     * each of them dirty, one with +80 == 1 */
    add r11d, 2                     /* 0x205 */
    cmp dword ptr [r14 + 0x3c], 0
    jne .vl_mid
    mov ecx, [r14 + 0x24]           /* rows allocated (<= the capacity H+20: the task's invariant) */
    cmp ecx, 64
    ja .vl_mid
    mov rsi, [r14 + 0x28]           /* the rows */
    xor r8d, r8d                    /* not deleted */
    xor r9d, r9d                    /* of them +80 == 1 */
    xor edi, edi                    /* of them clean */
    test ecx, ecx
    jz 3f
    cmp rsi, rdx
    jb .vl_end
    sub rsi, -0x80                  /* rsi = row + 0x80 (short displacements below) */
2:
    cmp byte ptr [rsi - 1], 0       /* +7F deleted */
    jne 4f
    inc r8d
    cmp byte ptr [rsi], 1           /* +80 */
    jne 5f
    inc r9d
    jmp 4f
5:
    cmp byte ptr [rsi + 1], 0       /* +81 */
    jne 4f
    inc edi
4:
    add rsi, 0x90
    dec ecx
    jnz 2b
3:
    cmp r8, [r12 + 40]
    jne .vl_end
    inc r11d                        /* 0x206 */
    test edi, edi
    jnz .vl_end
    test r9d, r9d
    jz .vl_end
    /* the new position in the task's own encoding, one 16-byte store (as at 067853AD) */
    movdqu xmm0, [r12 + 48]
    movdqu [r10 + 0x70], xmm0
.vl_call:
    call r15                        /* rsp % 16 == 0; SysV keeps rbx, rbp, r12-r15 */
    movzx eax, al
    mov [r13 + 0], rax
    push 1
    pop r11
.vl_end:
    mov [r13 + 8], r11              /* then .done, right below */

.done:
    lea rsp, [rbp - 40]
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret
