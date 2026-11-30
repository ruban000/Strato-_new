#!/usr/bin/env python3
"""Backport Eden's IAbs64 shader-IR fix to Strato's pinned shader-compiler submodule."""
from pathlib import Path

ROOT = Path("app/libraries/shader-compiler")

def replace_once(relative_path: str, old: str, new: str) -> None:
    path = ROOT / relative_path
    source = path.read_text()
    if new in source:
        return
    count = source.count(old)
    if count != 1:
        raise SystemExit(f"IAbs64 patch expected one match in {path}, found {count}")
    path.write_text(source.replace(old, new, 1))

replace_once(
    "frontend/ir/ir_emitter.h",
    "    [[nodiscard]] U32 IAbs(const U32& value);",
    "    [[nodiscard]] U32U64 IAbs(const U32U64& value);",
)
replace_once(
    "frontend/ir/ir_emitter.cpp",
    """U32 IREmitter::IAbs(const U32& value) {
    return Inst<U32>(Opcode::IAbs32, value);
}""",
    """U32U64 IREmitter::IAbs(const U32U64& value) {
    switch (value.Type()) {
    case Type::U32:
        return Inst<U32>(Opcode::IAbs32, value);
    case Type::U64:
        return Inst<U64>(Opcode::IAbs64, value);
    default:
        ThrowInvalidType(value.Type());
    }
}""",
)
replace_once(
    "frontend/ir/opcodes.inc",
    "OPCODE(IAbs32,                                              U32,            U32,                                                                            )",
    "OPCODE(IAbs32,                                              U32,            U32,                                                                            )\nOPCODE(IAbs64,                                              U64,            U64,                                                                            )",
)
replace_once(
    "backend/spirv/emit_spirv_instructions.h",
    "Id EmitIAbs32(EmitContext& ctx, Id value);",
    "Id EmitIAbs32(EmitContext& ctx, Id value);\nId EmitIAbs64(EmitContext& ctx, Id value);",
)
replace_once(
    "backend/spirv/emit_spirv_integer.cpp",
    """Id EmitIAbs32(EmitContext& ctx, Id value) {
    return ctx.OpSAbs(ctx.U32[1], value);
}""",
    """Id EmitIAbs32(EmitContext& ctx, Id value) {
    return ctx.OpSAbs(ctx.U32[1], value);
}

Id EmitIAbs64(EmitContext& ctx, Id value) {
    return ctx.OpSAbs(ctx.U64, value);
}""",
)
replace_once(
    "backend/glsl/emit_glsl_instructions.h",
    "void EmitIAbs32(EmitContext& ctx, IR::Inst& inst, std::string_view value);",
    "void EmitIAbs32(EmitContext& ctx, IR::Inst& inst, std::string_view value);\nvoid EmitIAbs64(EmitContext& ctx, IR::Inst& inst, std::string_view value);",
)
replace_once(
    "backend/glsl/emit_glsl_integer.cpp",
    """void EmitIAbs32(EmitContext& ctx, IR::Inst& inst, std::string_view value) {
    ctx.AddU32("{}=abs(int({}));", inst, value);
}""",
    """void EmitIAbs32(EmitContext& ctx, IR::Inst& inst, std::string_view value) {
    ctx.AddU32("{}=abs(int({}));", inst, value);
}

void EmitIAbs64(EmitContext& ctx, IR::Inst& inst, std::string_view value) {
    ctx.AddU32("{}=abs(int64_t({}));", inst, value);
}""",
)
replace_once(
    "backend/glasm/emit_glasm_instructions.h",
    "void EmitIAbs32(EmitContext& ctx, IR::Inst& inst, ScalarS32 value);",
    "void EmitIAbs32(EmitContext& ctx, IR::Inst& inst, ScalarS32 value);\nvoid EmitIAbs64(EmitContext& ctx, IR::Inst& inst, ScalarS32 value);",
)
replace_once(
    "backend/glasm/emit_glasm_integer.cpp",
    """void EmitIAbs32(EmitContext& ctx, IR::Inst& inst, ScalarS32 value) {
    ctx.Add("ABS.S {},{};", inst, value);
}""",
    """void EmitIAbs32(EmitContext& ctx, IR::Inst& inst, ScalarS32 value) {
    ctx.Add("ABS.S {},{};", inst, value);
}

void EmitIAbs64(EmitContext& ctx, IR::Inst& inst, ScalarS32 value) {
    ctx.Add("ABS.S64 {},{};", inst, value);
}""",
)
replace_once(
    "profile.h",
    "    bool has_broken_fp16_float_controls{};\n",
    "    bool has_broken_fp16_float_controls{};\n"
    "    /// Declaring fp32 denorm flush-to-zero miscompiles on Qualcomm drivers\n"
    "    bool has_broken_fp32_denorm_flush{};\n",
)
replace_once(
    "backend/spirv/emit_spirv.cpp",
    "        if (profile.support_fp32_denorm_flush) {",
    "        if (profile.support_fp32_denorm_flush && !profile.has_broken_fp32_denorm_flush) {",
)
print("Applied Eden IAbs64 and Qualcomm FP32 denorm shader backports (or verified it was already applied).")
