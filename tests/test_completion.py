"""Exercise candidate generation without a Tk display."""

from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from gui.patcher import default_rm_code
from gui.rm_symbols import RMNames, project_macros


class Completion(unittest.TestCase):
    def setUp(self):
        self.names = RMNames(["din", "valid_i"], ["dout"], macros=["BUILD_MODE"], params=["WIDTH"])

    def items(self, code):
        result = self.names.lookup(code)
        return result[1] if result else []

    def test_declarations(self):
        code = """
            localparam int COUNT_MAX = 4, COUNT_MIN = 1;
            parameter MASK_WIDTH = 8;
            typedef enum logic [1:0] { OP_ADD = 0, OP_XOR } opcode_t;
            typedef struct packed { int unused_field; } entry_t;
            automatic logic signed [WIDTH-1:0] partial_sum = fn(a, b), partial_buf[4];
            pkg::entry_t saved_entry;
            const bit [7:0] table_data[$] = '{1, 2};
            mailbox #(dut_txn) expected_mbx;
            opcode_t selected_op;
        """
        for name in ("COUNT_MAX", "COUNT_MIN", "MASK_WIDTH", "opcode_t", "OP_ADD", "OP_XOR",
                     "entry_t", "partial_sum", "partial_buf", "saved_entry", "table_data",
                     "expected_mbx", "selected_op"):
            with self.subTest(name=name):
                self.assertIn(name, dict(self.items(code + name[:-1])))
        self.assertFalse(self.items(code + "unused_"))
        self.assertEqual(self.items(code + "table_data.push_b"), [("push_back", "队列方法")])
        self.assertFalse(self.items(code + "partial_buf.push_b"))

    def test_shadowing_and_scope_end(self):
        code = """dut_txn snapshot;
            function int helper(input int previous_arg);
                int previous_var;
            endfunction
            function void calculate(int current_arg);
                begin : part
                    int snapshot, inner_temp;
        """
        self.assertFalse(self.items(code + "snapshot.di"))
        self.assertEqual(self.items(code + "inner_"), [("inner_temp", "局部变量")])
        code += "end : part\n"
        self.assertEqual(self.items(code + "snapshot.di"), [("din", "输入")])
        self.assertFalse(self.items(code + "previous_"))
        self.assertFalse(self.items(code + "inner_"))
        self.assertEqual(self.items(code + "hel"), [("helper", "函数")])
        self.assertEqual(self.items(code + "current_"), [("current_arg", "形参")])
        self.assertFalse(self.items(code + "endfunction\ncurrent_"))

    def test_loop_lifetime(self):
        loop = "for (int beat_idx = 0; beat_idx < 4; beat_idx++) "
        self.assertIn("beat_idx", dict(self.items("for (int beat_idx=0; beat_")))
        self.assertIn("beat_idx", dict(self.items(loop + "begin if (flag) begin x++; end beat_")))
        self.assertFalse(self.items(loop + "begin x++; end beat_"))
        loop = "foreach (matrix[row_idx, col_idx]) "
        self.assertIn("row_idx", dict(self.items(loop + "sum += row_")))
        self.assertIn("col_idx", dict(self.items(loop + "begin col_")))
        self.assertFalse(self.items(loop + "sum += 1; col_"))

    def test_template_arguments_and_aliases(self):
        for mode in ("multicycle", "pipe"):
            code = default_rm_code(mode, "A", True).split("exp_txn =")[0]
            self.assertEqual(self.items(code + "out_b"), [("out_beat_idx", "形参")])
            self.assertEqual(self.items(code + "exp_txn.check_"), [("check_dout", "检查标志")])
        code = """virtual function void calc_multicycle(string operation, const ref dut_txn beats[$],
                       int unsigned index, output dut_txn expected);
                    dut_txn scratch;
        """
        for obj in ("beats[index]", "win[i + 1]", "win [ offsets[i] ]", "scratch"):
            self.assertEqual(self.items(code + obj + ".di"), [("din", "输入")])
        self.assertFalse(self.items(code + "beats[index].check_"))
        self.assertFalse(self.items(code + "expected.di"))
        self.assertIn("check_dout", dict(self.items(code + "expected.ch")))
        self.assertIn("size", dict(self.items(code + "beats.si")))
        self.assertIn("clone", dict(self.items(code + "expected.cl")))
        self.assertIn("beat_valid", dict(self.items(code + "beats[0].beat_")))

    def test_macro_contexts(self):
        code = "`define MAX_BITS 8\n`define MAX_OF(a,b) \\\n ((a)>(b)?(a):(b))\nint MAX_LOCAL;\n"
        self.assertEqual(self.items("`def")[0], ("define", "预处理"))
        for context in ("`", "`ifdef ", "`ifndef ", "`elsif ", "`undef "):
            self.assertEqual(self.items(code + context + "MAX_"), [("MAX_BITS", "宏"), ("MAX_OF", "宏")])
        self.assertEqual(self.items(code + "MAX_"), [("MAX_LOCAL", "局部变量")])
        self.assertFalse(self.items(code + "`define MAX_"))
        self.assertFalse(self.items(code + "`undef MAX_OF\n`MAX_O"))
        self.assertEqual(self.items("`BUILD_"), [("BUILD_MODE", "宏")])
        self.assertFalse(self.items("`undefineall\n`BUILD_"))
        self.assertFalse(self.items("`build_"))

    def test_project_definitions(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            self.assertEqual(project_macros(root), set())
            for folder in ("rtl", "tb"):
                (root / folder).mkdir()
            (root / "rtl/rtl.f").write_text("+define+DEPTH=4+DEBUG // +define+IGNORED\n")
            (root / "tb/tb.f").write_text("+define+TB_MODE\n")
            (root / "tb/rm.svh").write_text("""`define BEFORE
`undef DEBUG
class custom_rm extends dut_rm_base;
`define STALE
endclass
`define AFTER
""")
            self.assertEqual(project_macros(root, "tb/rm.svh", "custom_rm"), {"BEFORE", "TB_MODE", "DEPTH"})

    def test_no_spurious_candidates(self):
        code = '/* int fake_var; */ string msg = "int fake_string;"; // `define FAKE_MACRO\n'
        for word in ("fake_", "`FAKE", "// exp_txn.", "/*\n in_txn.", '"str \\" in_txn.',
                     "other.di", "other.in_txn.di", "bogus::di", "   ", "8'h", "win[$", "din"):
            self.assertFalse(self.items(code + word), word)
        self.assertEqual(self.items(code + '/* " */ in_txn.di'), [("din", "输入")])

    def test_context_and_precedence(self):
        for prefix, name in (("dut_pkg::WI", "WIDTH"), ("dut_protocol::get_instr_c", "get_instr_cfg"),
                             ("log.wa", "warn"), ("$clo", "clog2"), ("$test$p", "test$plusargs"),
                             ("$sfor", "sformatf"), ("forea", "foreach"), ("logi", "logic"),
                             ("this.pro", "produced_cnt"), ("super.init_", "init_exp_from_in")):
            self.assertIn(name, dict(self.items(prefix)), prefix)
        self.assertEqual(self.items("int din, display_value; di"),
                         [("din", "局部变量"), ("display_value", "局部变量"), ("disable", "关键字"),
                          ("dist", "关键字")])
        self.assertEqual(self.items("int different; di")[0][0], "different")
        self.assertEqual(self.items("int edited; ed")[0][0], "edited")
        self.assertFalse(self.items("int removed; ed"))
