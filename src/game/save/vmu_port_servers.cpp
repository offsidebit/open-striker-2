// The eight VMU port server tasks (vmu_port_server_0 .. _7, 0C0328B0 + 4 * port), spawned by vmu_port_tasks_start.
//
// Each port has a 128-byte request record (0C1B2550 + 128 * port). The vmu_begin_operation_* starters store an
// operation code at +8 and its parameters at +20 .. +40; the port's server task waits for one, runs the card
// routine it names, stores the routine's result in the port's result word (0C1B2530 + 4 * port), clears the request
// (+0 .. +40) and calls the request's completion callback (+116), if any. With no request it sleeps one frame.
//
// The eight entry points are `bra` + `mov #port,r4` into one shared body that never returns, so the tasks are bound
// at register level with the NeverReturns result: the checker cannot replay them and the oracle covers them. The
// original keeps its constants in callee-saved registers for the whole run (r8 = vmu_slot_dispatch_read_blocks,
// r9 = the result word, r10 = -255, r11 = the port, r12 = the last result, r13 = 0, r14 = the request record);
// its callees and the task switch save them, so they are set here the same way. It has no frame of its own: every
// routine is called at the task's entry stack pointer, below the words pushed for its stack arguments.
#include "abi.h"
#include "guest.h"
#include "save/functions.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kRequests = 0x0C1B2550, kRequestShift = 7;  // one 128-byte request record per port
constexpr uint32_t kResults = 0x0C1B2530;                      // one result word per port
constexpr int32_t kNoDrive = -255;  // result of a routine that found no usable drive

constexpr uint32_t kTaskYield = 0x0C03F322;   // task_yield_thunk(): sleep one frame
constexpr uint32_t kLoopHead = 0x0C032942;

// The card routines the operation codes name (the original's jump table at 0C032968).
constexpr uint32_t kWriteFile = 0x0C0367DE;                 // vmu_write_file(drive, name, p3, p4, [date, p6])
constexpr uint32_t kWriteFileVerified = 0x0C0369E4;         // vmu_write_file_verified_dir(same)
constexpr uint32_t kDispatchReadBlocks = 0x0C033356;        // vmu_slot_dispatch_read_blocks(drive)

// A port's request record.
class PortRequest : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t operation() const { return load<uint32_t>(at(8)); }  // 0: none
    uint32_t drive() const { return load<uint32_t>(at(16)); }     // the drive the operation ran on
    void set_drive(uint32_t value) const { store<uint32_t>(at(16), value); }
    // The six parameters vmu_set_slot_params stores (1 .. 6). The first is a drive, or a file handle whose +40 word
    // is its drive (operations 4 .. 6).
    uint32_t parameter(uint32_t n) const { return load<uint32_t>(at(20 + 4 * (n - 1))); }
    uint32_t name() const { return at(44); }           // 16 bytes: the file name (vmu_set_slot_name)
    uint32_t second_name() const { return at(60); }    // 16 bytes
    uint32_t entry() const { return at(76); }          // 32 bytes: a directory entry
    uint32_t date() const { return at(108); }          // 8 bytes: a BCD date
    uint32_t callback() const { return load<uint32_t>(at(116)); }   // (port, operation, result, argument)
    uint32_t callback_argument() const { return load<uint32_t>(at(124)); }
    // The request words +0 .. +40, operation and parameters included.
    void clear() const {
        constexpr uint32_t kRequestWords = 11;
        for (uint32_t i = 0; i < kRequestWords; ++i) store<uint32_t>(at(4 * i), 0);
    }
};

constexpr uint32_t kHandleDrive = 40;

// Runs the operation of `request` and returns the routine's result, or nothing for the codes with no routine
// (0, 2, 19 and everything from 21 on).
bool run_operation(const PortRequest& request, uint32_t operation, uint32_t& result) {
    const uint32_t first = request.parameter(1);
    // Most operations record their first parameter as the request's drive; 4 .. 6 the drive of the handle it is.
    auto set_drive = [&] { request.set_drive(request.parameter(1)); };
    auto set_handle_drive = [&] { request.set_drive(load<uint32_t>(request.parameter(1) + kHandleDrive)); };
    switch (operation) {
        case 1:
            set_drive();
            result = static_cast<uint32_t>(call::vmu_slot_dispatch(first));
            return true;
        case 3: {
            set_drive();
            const PushedWords stack{request.parameter(5)};
            result = static_cast<uint32_t>(call::vmu_slot_dir_scan_main(first, request.entry(), request.parameter(3), request.date()));
            return true;
        }
        case 4:
            set_handle_drive();
            result = static_cast<uint32_t>(call::vmu_write_dir_entry(first, request.parameter(2)));
            return true;
        case 5:
            set_handle_drive();
            result = static_cast<uint32_t>(call::vmu_read_next_chain_block_wrap(first, request.parameter(2), request.parameter(3)));
            return true;
        case 6:
            set_handle_drive();
            result = static_cast<uint32_t>(call::vmu_write_dir_entry_chain(first, request.parameter(2), request.parameter(3)));
            return true;
        case 7:
            set_drive();
            result = static_cast<uint32_t>(call::vmu_delete_file_checked(first, request.name()));
            return true;
        case 8:
            set_drive();
            result = static_cast<uint32_t>(call::vmu_find_entry_then_write(first, request.name(), request.second_name()));
            return true;
        case 9:
            set_drive();
            result = static_cast<uint32_t>(call::vmu_slot_next_entry_loop(first, request.parameter(2)));
            return true;
        case 10:
            set_drive();
            result = static_cast<uint32_t>(call::vmu_find_entry_then_write_block(first, request.name(), request.parameter(3),
                                         request.parameter(4)));
            return true;
        case 11:
            set_drive();
            result = static_cast<uint32_t>(call::vmu_read_file(first, request.name(), request.parameter(3),
                                                               request.parameter(4)));
            return true;
        case 12:
        case 13: {
            set_drive();
            const PushedWords stack{request.parameter(6), request.date()};   // the date is the fifth argument
            result = call_game<uint32_t>(operation == 12 ? kWriteFile : kWriteFileVerified, first, request.name(),
                                         request.parameter(3), request.parameter(4));
            return true;
        }
        case 14: {
            set_drive();
            const PushedWords stack{request.parameter(5)};
            result =
                static_cast<uint32_t>(call::vmu_slot_next_entry_open(first, request.name(), request.parameter(3),
                                                                     request.parameter(4)));
            return true;
        }
        case 15:
            set_drive();
            result = static_cast<uint32_t>(call::vmu_entry_read_blocks_checked(first, request.parameter(2)));
            return true;
        case 16:
            set_drive();
            result = static_cast<uint32_t>(call::vmu_entry_write_blocks_checked(first, request.parameter(2)));
            return true;
        case 17:
            set_drive();
            result = static_cast<uint32_t>(call::vmu_delete_file_range(first, request.parameter(2), request.parameter(3)));
            return true;
        case 18:
            set_drive();
            result = static_cast<uint32_t>(call::vmu_slot_dispatch_read_blocks(first));
            return true;
        case 20: {
            set_drive();
            const PushedWords stack{request.parameter(5)};
            result = static_cast<uint32_t>(call::vmu_check_chain_write_entry(first, request.name(), request.parameter(3),
                                         request.parameter(4)));
            return true;
        }
        default: return false;
    }
}

[[noreturn]] void serve_port(Sh4Ctx& cpu, uint32_t port) {
    const PortRequest request(kRequests + (port << kRequestShift));
    const uint32_t resultWord = kResults + 4 * port;
    cpu.r[14] = request.address();
    cpu.r[9] = resultWord;
    cpu.r[10] = static_cast<uint32_t>(kNoDrive);
    cpu.r[8] = kDispatchReadBlocks;
    cpu.r[11] = port;
    cpu.r[13] = 0;
    for (;;) {
        const uint32_t operation = request.operation();
        uint32_t result = 0;
        if (!run_operation(request, operation, result)) {
            call_game(kTaskYield);
        } else {
            cpu.r[12] = result;
            if (static_cast<int32_t>(result) == kNoDrive) call::vmu_slot_entry_flag_check(request.drive());
            store<uint32_t>(resultWord, result);
            // The callback gets the operation word as it is now (read again after the routine, as the original
            // does), before the request is cleared.
            const uint32_t argument = request.callback_argument();
            const uint32_t finished = request.operation();
            request.clear();
            if (const uint32_t callback = request.callback()) call_game(callback, port, finished, result, argument);
        }
        loop_back_edge(kLoopHead);
    }
}

// One entry per port: the original's eight `bra` + `mov #port,r4` stubs.
template <uint32_t Port>
NeverReturns port_server(Sh4Ctx& cpu) {
    serve_port(cpu, Port);
}

}  // namespace
}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C0328B0, vmu_port_server_0, game::save::port_server<0>)
VS2_GAME_FUNCTION(0x0C0328B4, vmu_port_server_1, game::save::port_server<1>)
VS2_GAME_FUNCTION(0x0C0328B8, vmu_port_server_2, game::save::port_server<2>)
VS2_GAME_FUNCTION(0x0C0328BC, vmu_port_server_3, game::save::port_server<3>)
VS2_GAME_FUNCTION(0x0C0328C0, vmu_port_server_4, game::save::port_server<4>)
VS2_GAME_FUNCTION(0x0C0328C4, vmu_port_server_5, game::save::port_server<5>)
VS2_GAME_FUNCTION(0x0C0328C8, vmu_port_server_6, game::save::port_server<6>)
VS2_GAME_FUNCTION(0x0C0328CC, vmu_port_server_7, game::save::port_server<7>)
