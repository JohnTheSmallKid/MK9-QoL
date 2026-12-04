// MK9's menus run on its own script VM (MKScript, compiled .mko files in
// Startup.xxx). This is the bit of it the menu changes need. tools/mkscript.py
// disassembles the scripts.
//
// The VM keeps the running script context at 0x00E39DF4 and the script
// (program) it's running at 0x00E39DF8. Natives get their arguments from the
// instruction that called them, so "which native call is this" is just where
// the context's next instruction is (+8) relative to the code.
//
// An instruction is: handler, operand modes, argc | (source line << 16), args.
// Before patching anything we check that dword, so a different or modded
// script gets left alone.
#pragma once
#include <stdint.h>

namespace script {

inline uint32_t Read32(uint32_t address) { return *reinterpret_cast<uint32_t *>(address); }

inline uint32_t Context() { return Read32(0x00E39DF4); }
inline uint32_t Program() { return Read32(0x00E39DF8); }

// The program's sections (filled in when the game loads it).
inline uint32_t Globals(uint32_t program) { return Read32(program + 132); }
inline uint32_t Names(uint32_t program) { return Read32(program + 168); }   // the script's strings
inline uint32_t Code(uint32_t program) { return Read32(program + 188); }
inline uint32_t CodeSize(uint32_t program) { return Read32(program + 192) - Code(program); }

inline uint32_t Locals(uint32_t context) { return Read32(context + 16); }
inline int &Result(uint32_t context) { return *reinterpret_cast<int *>(context + 28); }

// Where the running script is, as an offset into its code.
inline uint32_t Position(uint32_t program, uint32_t context) { return Read32(context + 8) - Code(program); }

inline int &Global(uint32_t program, uint32_t offset) { return *reinterpret_cast<int *>(Globals(program) + offset); }

// The instruction at `offset` has `argc` arguments and came from source line `line`.
inline bool InstructionIs(uint32_t program, uint32_t offset, uint32_t argc, uint32_t line)
{
    return Read32(Code(program) + offset + 8) == ((line << 16) | argc);
}

// Operand for a global variable.
inline uint32_t GlobalOperand(uint32_t offset) { return 0x40000000 | offset; }

typedef int(__cdecl *Native)();

// The table entry the game calls for native `module`:`index`. Native ids in
// scripts are (module << 16) | index, and the scripts' calls get resolved
// through these tables when they load, so swap the entry before that.
uint32_t *NativeEntry(uint16_t module, int index);

}  // namespace script
