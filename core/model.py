import pathlib
from dataclasses import dataclass, field
from typing import List

@dataclass(slots=True)
class ParamInfo:
    """Represents a parsed Verilog/SystemVerilog parameter or localparam."""
    name: str
    param_kind: str          # "parameter" or "localparam"
    data_type: str           # e.g., "int", "logic [7:0]", or ""
    default_val: str         # e.g., "32", "(1 << ADDR_W)"

    @property
    def is_local(self) -> bool:
        return self.param_kind == "localparam"

    def decl_str(self, with_semicolon: bool = True) -> str:
        type_part = f" {self.data_type}" if self.data_type else ""
        semi = ";" if with_semicolon else ""
        return f"{self.param_kind}{type_part} {self.name} = {self.default_val}{semi}"


SCALAR_BASE_TYPES = {"", "logic", "wire", "reg", "bit", "tri", "wand", "wor"}
BUILTIN_INT_TYPES = {"byte", "shortint", "int", "longint", "integer", "time"}
BUILTINS = SCALAR_BASE_TYPES | BUILTIN_INT_TYPES


@dataclass(slots=True)
class PortInfo:
    """Represents a parsed Verilog/SystemVerilog module port."""
    name: str
    direction: str           # "input", "output", "inout"
    data_type: str           # "logic", "wire", "reg", "bit", or custom typedef
    is_signed: bool = False
    packed_dim: str = ""     # e.g., "[DATA_W-1:0]" or "[3:0][7:0]"
    unpacked_dim: str = ""   # e.g., "[0:3]" or "[0:3][0:1]"

    @property
    def is_custom_type(self) -> bool:
        return self.data_type.strip() not in BUILTINS

    @property
    def is_scalar(self) -> bool:
        if self.unpacked_dim or self.data_type.strip() not in SCALAR_BASE_TYPES:
            return False
        dim = self.packed_dim.replace(" ", "")
        return dim in ("", "[0:0]")

    @property
    def has_unpacked(self) -> bool:
        return bool(self.unpacked_dim.strip())

    @property
    def unpacked_dim_list(self) -> List[str]:
        if not self.unpacked_dim.strip():
            return []
        dims: List[str] = []
        depth = 0
        start = -1
        for i, ch in enumerate(self.unpacked_dim):
            if ch == "[":
                if depth == 0:
                    start = i
                depth += 1
            elif ch == "]":
                depth -= 1
                if depth == 0 and start != -1:
                    dims.append(self.unpacked_dim[start : i + 1])
                    start = -1
        return dims

    def sv_var_type(self) -> str:
        """Returns a variable-compatible SV type (converts wire/reg/empty to logic)."""
        base = self.data_type.strip()
        if not base or base in ("wire", "tri", "wand", "wor", "reg"):
            base = "logic"
        sign_str = " signed" if self.is_signed else ""
        p_dim = f" {self.packed_dim}" if self.packed_dim else ""
        return f"{base}{sign_str}{p_dim}"

    def sv_net_type(self) -> str:
        """Returns a net-compatible SV type for inout tri-state wires."""
        sign_str = " signed" if self.is_signed else ""
        p_dim = f" {self.packed_dim}" if self.packed_dim else ""
        return f"wire{sign_str}{p_dim}"

    def zero_literal(self) -> str:
        ndims = len(self.unpacked_dim_list)
        if ndims == 0:
            return "'0"
        lit = "'0"
        for _ in range(ndims):
            lit = f"'{{default: {lit}}}"
        return lit

    def ones_literal(self) -> str:
        return "'{default: '1}" if self.has_unpacked else "'1"


@dataclass(slots=True)
class DutInfo:
    """Aggregated information extracted from the DUT top module."""
    module_name: str
    dut_file: pathlib.Path
    pkg_imports: List[str] = field(default_factory=list)
    params: List[ParamInfo] = field(default_factory=list)
    ports: List[PortInfo] = field(default_factory=list)
    clk_name: str = "tb_clk"
    has_clk_port: bool = False
    rst_name: str = "tb_rst_n"
    has_rst_port: bool = False
    rst_pol: str = "low"     # "low" or "high"
    # Build metadata
    include_dirs: List[pathlib.Path] = field(default_factory=list)
    defines: List[str] = field(default_factory=list)
    interfaces: dict = field(default_factory=dict)


def _port_text(p) -> str:
    parts = [p.direction, p.data_type or "logic"]
    if p.is_signed:
        parts.append("signed")
    if p.packed_dim:
        parts.append(p.packed_dim)
    parts.append(p.name)
    if p.unpacked_dim:
        parts.append(p.unpacked_dim)
    return " ".join(parts)


def dut_to_dict(d) -> dict:
    """Convert gen_sv_ut.DutInfo into a JSON-serialisable dict (duck-typed, no import)."""
    return {
        "module": d.module_name,
        "dut_file": str(pathlib.Path(d.dut_file).resolve()),
        "clk_name": d.clk_name,
        "has_clk_port": bool(d.has_clk_port),
        "rst_name": d.rst_name,
        "has_rst_port": bool(d.has_rst_port),
        "params": [
            {"kind": p.param_kind, "name": p.name, "text": p.decl_str(False)}
            for p in d.params
        ],
        "ports": [{"name": p.name, "direction": p.direction, "text": _port_text(p)} for p in d.ports],
    }
