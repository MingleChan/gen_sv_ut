// =============================================================================
// [文件功能]: 轻量级分级日志与错误熔断管理器 (dut_logger)，支持 DEBUG/INFO/WARN/ERROR/FATAL
//            五级日志过滤、+TIMESCALE 时间戳格式化配置、全局错误计数统计及最大错误数自动熔断。
// [经典用法]: 环境各组件共享同一个 dut_logger 实例；仿真命令行可通过 +VERBOSITY=DEBUG
//            切换打印粒度、+TIMESCALE=1ns/1ps 配置 %0t 显示格式、+MAX_ERR=20 设定熔断阈值。
// [使用指南]: 通用基础设施组件，开箱即用，通常无需用户手动修改。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_DUT_LOGGER_SV
`define @@TOP_MODULE_UPPER@@_DUT_LOGGER_SV

typedef enum int {
    LOG_DEBUG = 0,
    LOG_INFO  = 1,
    LOG_WARN  = 2,
    LOG_ERROR = 3,
    LOG_FATAL = 4
} log_level_e;

class dut_logger;
    protected static bit m_timeformat_inited = 1'b0;

    string       name;
    log_level_e  verbosity      = LOG_INFO;
    int unsigned debug_cnt      = 0;
    int unsigned info_cnt       = 0;
    int unsigned warn_cnt       = 0;
    int unsigned error_cnt      = 0;
    int unsigned max_error_cnt  = 20;

    function new(string name = "UT_LOG", log_level_e default_lvl = LOG_INFO);
        this.name      = name;
        this.verbosity = default_lvl;
        apply_plusargs();
    endfunction

    protected static function bit parse_ts_token(
        input  string tok,
        output int    base_exp,
        output int    eff_exp,
        output string unit_suffix
    );
        string s       = tok.tolower();
        int    mag_exp = 0;
        int    i       = 0;
        string num_s   = "";
        string u_s     = "";

        while (i < s.len() && s[i] >= "0" && s[i] <= "9") begin
            num_s = {num_s, s.substr(i, i)};
            i++;
        end
        u_s = s.substr(i, s.len() - 1);

        case (num_s)
            "", "1": mag_exp = 0;
            "10"   : mag_exp = 1;
            "100"  : mag_exp = 2;
            default: return 1'b0;
        endcase

        case (u_s)
            "s" : begin base_exp =   0; unit_suffix = "s";  end
            "ms": begin base_exp =  -3; unit_suffix = "ms"; end
            "us": begin base_exp =  -6; unit_suffix = "us"; end
            "ns": begin base_exp =  -9; unit_suffix = "ns"; end
            "ps": begin base_exp = -12; unit_suffix = "ps"; end
            "fs": begin base_exp = -15; unit_suffix = "fs"; end
            default: return 1'b0;
        endcase

        eff_exp = base_exp + mag_exp;
        return 1'b1;
    endfunction

    protected static function bit parse_timescale_str(
        input  string ts_str,
        output int    unit_exp,
        output int    prec_digits,
        output string unit_suffix
    );
        int    slash_idx = -1;
        int    u_base, u_eff, p_base, p_eff;
        string p_suffix;

        for (int idx = 0; idx < ts_str.len(); idx++) begin
            if (ts_str[idx] == "/") begin
                slash_idx = idx;
                break;
            end
        end
        if (slash_idx <= 0 || slash_idx >= ts_str.len() - 1) return 1'b0;

        if (!parse_ts_token(ts_str.substr(0, slash_idx - 1), u_base, u_eff, unit_suffix)) return 1'b0;
        if (!parse_ts_token(ts_str.substr(slash_idx + 1, ts_str.len() - 1), p_base, p_eff, p_suffix)) return 1'b0;
        if (p_eff > u_eff) return 1'b0;

        unit_exp    = u_base;
        prec_digits = (u_base > p_eff) ? (u_base - p_eff) : 0;
        return 1'b1;
    endfunction

    // Initialize global $timeformat once from runtime +TIMESCALE=<unit>/<prec> (default 1ns/1ps)
    static function void init_timeformat();
        string ts_arg      = "1ns/1ps";
        int    ts_unit_exp = -9;
        int    ts_prec_dig = 3;
        string ts_suffix   = "ns";

        if (m_timeformat_inited) return;
        m_timeformat_inited = 1'b1;

        if ($value$plusargs("TIMESCALE=%s", ts_arg)) begin
            if (parse_timescale_str(ts_arg, ts_unit_exp, ts_prec_dig, ts_suffix)) begin
                $display("[LOGGER] Runtime override +TIMESCALE=%s", ts_arg);
            end else begin
                $display("[LOGGER][WARN] Invalid +TIMESCALE=%s (expected e.g. 1ns/1ps), defaulting to 1ns/1ps", ts_arg);
                ts_unit_exp = -9;
                ts_prec_dig = 3;
                ts_suffix   = "ns";
            end
        end
        $timeformat(ts_unit_exp, ts_prec_dig, ts_suffix, 1);
    endfunction

    // Parse runtime +TIMESCALE=<u/p>, +VERBOSITY=<DEBUG|INFO|WARN|ERROR|FATAL> and +MAX_ERR=<int>
    virtual function void apply_plusargs();
        string lvl_str;
        int    max_err_arg;
        init_timeformat();
        if ($value$plusargs("VERBOSITY=%s", lvl_str)) begin
            case (lvl_str.toupper())
                "DEBUG": verbosity = LOG_DEBUG;
                "INFO" : verbosity = LOG_INFO;
                "WARN" : verbosity = LOG_WARN;
                "ERROR": verbosity = LOG_ERROR;
                "FATAL": verbosity = LOG_FATAL;
                default: $display("[WARN][%s] Unknown +VERBOSITY=%s, keeping default.", name, lvl_str);
            endcase
        end
        if ($value$plusargs("MAX_ERR=%d", max_err_arg) && max_err_arg > 0) begin
            max_error_cnt = max_err_arg;
        end
    endfunction

    virtual function void debug(string tag, string msg);
        debug_cnt++;
        if (verbosity <= LOG_DEBUG) begin
            $display("[%0t][DEBUG][%s] %s", $time, tag, msg);
        end
    endfunction

    virtual function void info(string tag, string msg);
        info_cnt++;
        if (verbosity <= LOG_INFO) begin
            $display("[%0t][INFO ][%s] %s", $time, tag, msg);
        end
    endfunction

    virtual function void warn(string tag, string msg);
        warn_cnt++;
        if (verbosity <= LOG_WARN) begin
            $display("[%0t][WARN ][%s] %s", $time, tag, msg);
        end
    endfunction

    virtual function void error(string tag, string msg);
        error_cnt++;
        if (verbosity <= LOG_ERROR) begin
            $display("[%0t][ERROR][%s] %s", $time, tag, msg);
        end
        if (error_cnt >= max_error_cnt) begin
            fatal(tag, $sformatf("Reached max_error_cnt (%0d), aborting simulation!", max_error_cnt));
        end
    endfunction

    virtual function void fatal(string tag, string msg);
        error_cnt++;
        $display("[%0t][FATAL][%s] %s", $time, tag, msg);
        report_summary();
        $display("========================================================================");
        $display("  [TB_TOP] SIMULATION FAIL (FATAL ABORT)  |  DUT: @@TOP_MODULE@@");
        $display("========================================================================");
        $fatal(1, msg);
    endfunction

    virtual function void report_summary();
        $display("------------------------------------------------------------------------");
        $display("  [LOGGER SUMMARY] INFO: %0d | WARN: %0d | ERROR: %0d (MaxAllowed: %0d)",
                 info_cnt, warn_cnt, error_cnt, max_error_cnt);
        $display("------------------------------------------------------------------------");
    endfunction

endclass : dut_logger

// Lazy-evaluated debug logging macro: avoids $sformatf / sprint() overhead when verbosity > LOG_DEBUG
`define DUT_LOG_DBG(LOG_H, TAG, MSG_EXPR) \
    do begin \
        if ((LOG_H) != null) begin \
            LOG_H.debug_cnt++; \
            if (LOG_H.verbosity <= LOG_DEBUG) begin \
                $display("[%0t][DEBUG][%s] %s", $time, (TAG), (MSG_EXPR)); \
            end \
        end \
    end while (0)

`endif // @@TOP_MODULE_UPPER@@_DUT_LOGGER_SV
