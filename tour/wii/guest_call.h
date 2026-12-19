// Calling a function of the recompiled game from host code, for a tour::Game on wiikit.
//
// In a static recompilation every guest function is a host function that takes the
// guest's registers (PPCContext). To call one: copy the registers the game had at the
// hook, move the stack pointer (r1) down to make room, put the arguments where the
// PowerPC calling convention wants them (whole numbers and pointers in r3..r10,
// floating point in f1..f8), call, and read the answer from r3 (or f1).
//
//     tour::wii::GuestCall c(*wpad_context_get());
//     uint32_t v = c.scratch(16);              // guest memory for a struct argument
//     st32(v, 1); st32(v + 4, 2);
//     uint32_t r = c.arg(v).arg(7).call(0x800B592Cu);
//
// Only from the game's own thread, at a point where it is safe for the game to run
// one of its functions (a controller read, a frame hook). Header-only.
#pragma once
#include "ppc.h"
#include "rt.h"
#include <cstdint>

namespace tour::wii {

class GuestCall {
public:
    // `scratch_bytes`: room for scratch(); 0x100 more is kept below it for the callee.
    explicit GuestCall(const PPCContext& at, uint32_t scratch_bytes = 0x100) : c_(at) {
        const uint32_t back = c_.r[1];
        c_.r[1] = (back - 0x100 - ((scratch_bytes + 15) & ~15u)) & ~15u;
        st32(c_.r[1], back);                               // the back chain, as a real frame has
        free_ = c_.r[1] + 0x100;
        end_ = back;
    }
    // Guest address of `bytes` of the carved frame, 8-byte aligned. 0 when full.
    uint32_t scratch(uint32_t bytes) {
        uint32_t a = (free_ + 7) & ~7u;
        if (a + bytes > end_) return 0;
        free_ = a + bytes;
        return a;
    }
    GuestCall& arg(uint32_t v) {
        if (gpr_ <= 10) c_.r[gpr_++] = v;
        return *this;
    }
    GuestCall& farg(double v) {
        if (fpr_ <= 8) c_.f[fpr_++] = v;
        return *this;
    }
    // Calls the function at `addr` and returns r3. The arguments are kept, so the same
    // call can be made again (a scan); ctx() holds the registers after the call.
    uint32_t call(uint32_t addr) {
        PPCContext c = c_;
        ppc_call_indirect(c, addr);
        after_ = c;
        return c.r[3];
    }
    // Starts over with no arguments (the scratch memory stays).
    GuestCall& reset_args() { gpr_ = 3; fpr_ = 1; return *this; }
    const PPCContext& ctx() const { return after_; }

private:
    PPCContext c_, after_{};
    uint32_t free_ = 0, end_ = 0;
    int gpr_ = 3, fpr_ = 1;
};

}  // namespace tour::wii
