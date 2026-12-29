# ============================================================================
# File : sim/Makefile (工具链: 合见工软 UVS + UVD)
# DUT  : @@TOP_MODULE@@
#
# 常用命令:
#   make                                  # 编译并跑默认用例 (TC=tc_sanity)
#   make comp                             # 仅编译（生成可执行文件 uvsim）
#   make run TC=tc_sanity WAVE=1          # 仅仿真冒烟用例并导出 USDB 波形
#   make all TC=tc_random SEED=42 WAVE=1  # 编译+指定种子复现随机用例并打波形
#   make regress                          # 多种子回归 + 收集覆盖率数据库
#   make gui TC=tc_random SEED=42         # 用 UVD 打开指定用例的设计库与波形
#   make cov_gui TC=tc_random SEED=42     # 用 UVD 打开指定用例的覆盖率数据库
#   make clean                            # 仅清理已知仿真产物
# ============================================================================
# 1. DUT 与激励参数
TOP      := @@TOP_MODULE@@
TC       ?= tc_sanity
SEED     ?= 123456
#SEED    ?= $(shell date +%s)
TXN_NUM  ?= 100

# 2. 回归配置（支持 用例列表 x 种子列表 组合回归）
# 每个任务独立日志；默认只运行 tc_sanity。多用例请明确列出用例名（如 REGRESS_TCS="tc_sanity tc_random"）。
# +TC=all 仅为兼容入口，混合用例日志不用于正式签核。
REGRESS_TCS    := tc_sanity
REGRESS_JOBS   ?= 1
REGRESS_SEEDS  := 101 102 103 104 105
REGRESS_WAVE   := 0
REGRESS_COV    := 1
# 回归日志判定关键字（请按你 Testbench 的实际打印格式调整）
FAIL_PATTERN   := (\[FAIL\]|\[ERROR\]|TEST_FAIL|assert on)

# 3. 源码与基础编译配置（建议将源码和 filelist 放在sim目录之外，避免 clean 误删）
RTL_FILELIST   := ../rtl/rtl.f
TB_FILELIST    := ../tb/tb.f
INC_DIRS       :=
DEFINES        ?=
TIMESCALE      := 1ns/1ps
# 如需挂载 DPI-C 参考模型，在此追加 C/C++ 源文件路径
@@IF F09_ENABLED@@DPI_SRCS       := svut_dpi_bridge.cpp
# Supply only the documented DPI C++ linker flags of the chosen simulator.
F09_DPI_LINK_FLAGS ?=
@@ENDIF@@@@IFNOT F09_ENABLED@@DPI_SRCS       :=
@@ENDIF@@
# 4. 功能开关（0: 关闭, 1: 开启）
SVUT ?= svut
MODE ?= normal
ifeq ($(filter $(MODE),debug normal coverage),)
  $(error MODE must be debug, normal or coverage)
endif
WAVE ?= $(if $(filter debug,$(MODE)),1,0)
COV  ?= $(if $(filter coverage,$(MODE)),1,0)
VERBOSITY ?= $(if $(filter debug,$(MODE)),DEBUG,INFO)
EXTRA_ARGS ?=

# 5. 覆盖率指标与独立输出目录
COV_METRICS    := stmt,cond,tgl,fsm,assert,group
LOG_DIR        := log
WAVE_DIR       := wave
COV_DIR        := cov

# 6. 环境变量
export LD_LIBRARY_PATH := ${VERDI_HOME}/share/PLI/IUS/LINUX64:${VERDI_HOME}/share/PLI/IUS/LINUX:${LD_LIBRARY_PATH}
# TODO [可选]: 按需补充仿真依赖的环境变量（如 UNICORE_GIT_ROOT）；编译目录/宏/DPI 源文件见上方第 3 节
export UNICORE_GIT_ROOT :=


# 7. 工具命令与脚本自身文件名
UVS            := uvs
SIM_EXEC       := ./uvsim
UVD            := uvd
MAKEFILE_NAME  := $(notdir $(firstword $(MAKEFILE_LIST)))
TC_CLEAN       := $(strip $(TC))
SEED_CLEAN     := $(strip $(SEED))
RUN_TAG        := $(TC_CLEAN)_$(if $(SEED_CLEAN),$(SEED_CLEAN),rand)
WAVE_FILE      := $(WAVE_DIR)/wave_$(RUN_TAG).usdb

# ==============================================================================
# 编译选项组装 (UVS)
# ==============================================================================
COMP_OPTS := -sv -top tb_top
COMP_OPTS += -timescale $(TIMESCALE)
COMP_OPTS += -filelist $(RTL_FILELIST)
COMP_OPTS += -filelist $(TB_FILELIST)
COMP_OPTS += $(addprefix -include ,$(INC_DIRS))
COMP_OPTS += $(addprefix -define ,$(DEFINES))
COMP_OPTS += -logfile $(LOG_DIR)/comp.log

ifneq ($(strip $(DPI_SRCS)),)
  COMP_OPTS += $(DPI_SRCS)
@@IF F09_ENABLED@@  COMP_OPTS += $(F09_DPI_LINK_FLAGS)
@@ENDIF@@endif

ifeq ($(WAVE), 1)
  COMP_OPTS += -ddb -usdbon
endif

ifeq ($(COV), 1)
  COMP_OPTS += -cov $(COV_METRICS) -covdir $(COV_DIR)/uvs.cdb
endif

# ==============================================================================
# 仿真选项组装 (uvsim)
# ==============================================================================
SIM_OPTS := -logfile $(LOG_DIR)/sim_$(RUN_TAG).log
SIM_OPTS += +VERBOSITY=$(VERBOSITY) $(EXTRA_ARGS)
SIM_OPTS += +TC=$(TC_CLEAN)
# Run identity inherited from Studio or created per standalone make launch.
# Preserve exact TC and seed spelling.
# The Studio supplies its run UUID; the CLI regression scheduler may override
# E03_RUN_ID once for every task in the same run. Never derive a run identity
# from a seed or the log directory, and keep the original seed spelling.
E03_RUN_ID := $(if $(strip $(SVUT_EVENT_RUN)),$(SVUT_EVENT_RUN),$(if $(strip $(SVUT_RUN_EVENTS)),$(SVUT_RUN_EVENTS),run-$(shell date +%s%N)-$(shell echo $$$$)))
export E03_RUN_ID
SIM_OPTS += +SVUT_EVENT_RUN="$$E03_RUN_ID" +SVUT_EVENT_TASK=$(RUN_TAG)
ifeq ($(REGRESS_BINS),1)
  SIM_OPTS += +UT_BIN_FILE=$(LOG_DIR)/regress_$(RUN_TAG).bins
endif
SIM_OPTS += +TXN_NUM=$(strip $(TXN_NUM))

ifneq ($(SEED_CLEAN),)
  SIM_OPTS += -fixed_seed $(SEED_CLEAN)
else
  SIM_OPTS += -nonfixed_seed
endif

ifeq ($(WAVE), 1)
  SIM_OPTS += -usdb=all +usdbfile=$(WAVE_FILE)
endif

ifeq ($(COV), 1)
  SIM_CDB := $(COV_DIR)/$(RUN_TAG)/uvs.cdb
  SIM_OPTS += -cov $(COV_METRICS) +covdir=$(SIM_CDB)
endif

# ==============================================================================
# 目标规则
# ==============================================================================
.PHONY: all comp sim run regress report wave gui cov_gui clean

ifeq ($(SKIP_COMP), 1)
all:
	@$(MAKE) --no-print-directory sim
else
all: comp
	@$(MAKE) --no-print-directory sim
endif

comp:
	@mkdir -p $(LOG_DIR)
ifeq ($(COV), 1)
	@mkdir -p $(COV_DIR)
endif
ifeq ($(WAVE), 1)
	@find . -maxdepth 1 \( -name '*.db' -o -name '*.ddb' \) | grep -q . || rm -f .uvs-key
endif
ifeq ($(COV), 1)
	@[ -e "$(COV_DIR)/uvs.cdb" ] && [ -e "$(COV_DIR)/.comp_base.cdb" ] || rm -f .uvs-key
endif
	"$(SVUT)" uvs compile $(UVS) $(COMP_OPTS)
ifeq ($(COV), 1)
	@if [ ! -e "$(COV_DIR)/.comp_base.cdb" ]; then cp -a $(COV_DIR)/uvs.cdb $(COV_DIR)/.comp_base.cdb; fi
endif

# run 作为 sim 的别名
run: sim

sim:
	@if [ ! -x "$(SIM_EXEC)" ]; then \
		echo "Error: 未找到 $(SIM_EXEC)，请先执行 make comp"; \
		exit 1; \
	fi
	@mkdir -p $(LOG_DIR)
ifeq ($(WAVE), 1)
	@DB_PATH=$$(find . -maxdepth 1 \( -name '*.db' -o -name '*.ddb' \) | head -n 1); \
	if [ -z "$$DB_PATH" ]; then \
		echo "Error: 未找到编译期设计库 (*.db/*.ddb)，当前 $(SIM_EXEC) 未开启波形编译"; \
		echo "提示: 请先使用 debug 模式运行（或执行 make all MODE=debug TC=$(TC_CLEAN) SEED=$(SEED_CLEAN)）"; \
		exit 1; \
	fi
	@mkdir -p $(WAVE_DIR)
	@rm -f $(WAVE_FILE)
endif
ifeq ($(COV), 1)
	@if [ ! -e "$(COV_DIR)/.comp_base.cdb" ]; then \
		echo "Error: 未找到编译期覆盖率基线 ($(COV_DIR)/.comp_base.cdb)，请先执行 make comp COV=1"; \
		exit 1; \
	fi
	@mkdir -p $(COV_DIR)/$(RUN_TAG)
	@rm -rf $(SIM_CDB)
	@cp -a $(COV_DIR)/.comp_base.cdb $(SIM_CDB)
endif
	$(SIM_EXEC) $(SIM_OPTS)

# 一次编译，按 REGRESS_TCS x REGRESS_SEEDS 执行多用例多种子回归
regress:
	@case "$(REGRESS_JOBS)" in [1-9]|[1-5][0-9]|6[0-4]) ;; *) echo "REGRESS_JOBS 必须是 1 到 64 的整数"; exit 2;; esac
ifneq ($(SKIP_COMP), 1)
	@$(MAKE) --no-print-directory comp \
		WAVE="$(REGRESS_WAVE)" \
		COV="$(REGRESS_COV)" \
		DEFINES="$(DEFINES)" \
		INC_DIRS="$(INC_DIRS)"
endif
	@"$(SVUT)" uvs regress "$(MAKE)" "$(LOG_DIR)" "$(TOP)" \
		"$(REGRESS_JOBS)" "$(REGRESS_TCS)" "$(REGRESS_SEEDS)" \
		"$(REGRESS_WAVE)" "$(REGRESS_COV)" "$(strip $(TXN_NUM))" '$(FAIL_PATTERN)'

report:
	"$(SVUT)" uvs report "$(LOG_DIR)"

gui:
	@if ! command -v $(UVD) >/dev/null 2>&1; then \
		echo "Error: 未找到波形查看器 $(UVD)，请检查 PATH 或 EDA 环境变量"; \
		exit 127; \
	fi; \
	DB_PATH=$$(find . -maxdepth 1 \( -name '*.db' -o -name '*.ddb' \) | head -n 1); \
	if [ -z "$$DB_PATH" ] || [ ! -e "$(WAVE_FILE)" ]; then \
		echo "Error: 未找到设计库 (*.db/*.ddb) 或波形数据库 ($(WAVE_FILE))"; \
		echo "提示: 请先使用 debug 模式运行（或执行 make all MODE=debug TC=$(TC_CLEAN) SEED=$(SEED_CLEAN)）以生成波形数据库"; \
		exit 1; \
	fi; \
	mkdir -p "$(LOG_DIR)"; \
	UVD_LOG="$(LOG_DIR)/uvd_$(RUN_TAG).log"; \
	if command -v setsid >/dev/null 2>&1; then \
		setsid $(UVD) -d "$$DB_PATH" -u "$(WAVE_FILE)" </dev/null >"$$UVD_LOG" 2>&1 & \
	else \
		nohup $(UVD) -d "$$DB_PATH" -u "$(WAVE_FILE)" </dev/null >"$$UVD_LOG" 2>&1 & \
	fi; \
	UVD_PID=$$!; \
	sleep 0.5 2>/dev/null || sleep 1; \
	if ! kill -0 "$$UVD_PID" 2>/dev/null; then \
		wait "$$UVD_PID"; RC=$$?; \
		if [ "$$RC" -ne 0 ]; then \
			echo "Error: $(UVD) 启动失败 (exit $$RC)，详情见 $$UVD_LOG:"; \
			cat "$$UVD_LOG"; \
			exit "$$RC"; \
		fi; \
	fi; \
	echo "已启动 $(UVD) (PID $$UVD_PID): $$DB_PATH / $(WAVE_FILE)"

cov_gui:
	@if ! command -v $(UVD) >/dev/null 2>&1; then \
		echo "Error: 未找到覆盖率查看器 $(UVD)，请检查 PATH 或 EDA 环境变量"; \
		exit 127; \
	fi; \
	COV_PATH="$(COV_DIR)/$(RUN_TAG)/uvs.cdb"; \
	if [ ! -e "$$COV_PATH" ]; then \
		echo "Error: 未找到覆盖率数据库 ($$COV_PATH)"; \
		echo "提示: 请先使用 coverage 模式运行（或执行 make all MODE=coverage TC=$(TC_CLEAN) SEED=$(SEED_CLEAN)）"; \
		exit 1; \
	fi; \
	mkdir -p "$(LOG_DIR)"; \
	UVD_LOG="$(LOG_DIR)/uvd_cov_$(RUN_TAG).log"; \
	if command -v setsid >/dev/null 2>&1; then \
		setsid $(UVD) -ucdb "$$COV_PATH" </dev/null >"$$UVD_LOG" 2>&1 & \
	else \
		nohup $(UVD) -ucdb "$$COV_PATH" </dev/null >"$$UVD_LOG" 2>&1 & \
	fi; \
	UVD_PID=$$!; \
	sleep 0.5 2>/dev/null || sleep 1; \
	if ! kill -0 "$$UVD_PID" 2>/dev/null; then \
		wait "$$UVD_PID"; RC=$$?; \
		if [ "$$RC" -ne 0 ]; then \
			echo "Error: $(UVD) 启动失败 (exit $$RC)，详情见 $$UVD_LOG:"; \
			cat "$$UVD_LOG"; \
			exit "$$RC"; \
		fi; \
	fi; \
	echo "已启动 $(UVD) (PID $$UVD_PID): $$COV_PATH"

# 仅清理工具产物
clean:
	@rm -f ./.uvs-key ./log/report.html ./log/regress_*.bins ./uvsim ./log/comp.log ./log/sim_*.log ./log/regress_summary.log ./wave/wave_*.usdb
	@rm -rf ./cov/uvs.cdb ./cov/.comp_base.cdb ./cov/*/uvs.cdb
