// =============================================================================
// [文件功能]: 轻量级分级日志与错误熔断管理器 (dut_logger)，支持 DEBUG/INFO/WARN/ERROR/FATAL
//            五级日志过滤、仿真时间戳格式化打印、全局错误计数统计及最大错误数自动熔断。
// [经典用法]: 环境各组件共享同一个 dut_logger 实例；仿真命令行可通过 +VERBOSITY=DEBUG
//            动态切换打印粒度，或通过 set_max_errors() 设定错误熔断阈值。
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

    // Parse runtime +VERBOSITY=<DEBUG|INFO|WARN|ERROR|FATAL> and +MAX_ERR=<int>
    virtual function void apply_plusargs();
        string lvl_str;
        int    max_err_arg;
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
        $finish;
    endfunction

    virtual function void report_summary();
        $display("------------------------------------------------------------------------");
        $display("  [LOGGER SUMMARY] INFO: %0d | WARN: %0d | ERROR: %0d (MaxAllowed: %0d)",
                 info_cnt, warn_cnt, error_cnt, max_error_cnt);
        $display("------------------------------------------------------------------------");
    endfunction

endclass : dut_logger

`endif // @@TOP_MODULE_UPPER@@_DUT_LOGGER_SV
