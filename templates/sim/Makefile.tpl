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
REGRESS_TCS    := all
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
DPI_SRCS       :=

# 4. 功能开关（0: 关闭, 1: 开启）
PYTHON ?= python3
MODE ?= normal
ifeq ($(filter $(MODE),debug normal fast coverage),)
  $(error MODE must be debug, normal, fast or coverage)
endif
WAVE ?= $(if $(filter debug,$(MODE)),1,0)
COV  ?= $(if $(filter coverage,$(MODE)),1,0)
VERBOSITY ?= $(if $(filter debug,$(MODE)),DEBUG,$(if $(filter fast,$(MODE)),WARN,INFO))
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
endif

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
  SIM_OPTS += -cov $(COV_METRICS) +covdir=$(COV_DIR)/uvs.cdb
endif

# ==============================================================================
# 目标规则
# ==============================================================================
.PHONY: all comp sim run regress report wave gui cov_gui clean

all: comp
	@$(MAKE) --no-print-directory sim

comp:
	@mkdir -p $(LOG_DIR)
ifeq ($(COV), 1)
	@mkdir -p $(COV_DIR)
	@rm -rf $(COV_DIR)/uvs.cdb $(COV_DIR)/.comp_base.cdb
endif
ifeq ($(MODE)$(WAVE)$(COV)$(strip $(DPI_SRCS)),fast00)
	$(PYTHON) uvs_tools.py $(UVS) $(COMP_OPTS)
else
	@rm -f .uvs-key
	$(UVS) $(COMP_OPTS)
endif
ifeq ($(COV), 1)
	@cp -a $(COV_DIR)/uvs.cdb $(COV_DIR)/.comp_base.cdb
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
	@DB_PATH=$$(find . -maxdepth 1 -name '*.db' | head -n 1); \
	if [ -z "$$DB_PATH" ]; then \
		echo "Error: 未找到编译期设计库 (*.db)，当前 $(SIM_EXEC) 未开启波形编译"; \
		echo "提示: 请先执行 make comp WAVE=1（或 make all TC=$(TC_CLEAN) SEED=$(SEED_CLEAN) WAVE=1）"; \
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
	@rm -rf $(COV_DIR)/uvs.cdb
	@cp -a $(COV_DIR)/.comp_base.cdb $(COV_DIR)/uvs.cdb
endif
	@set +e; \
	echo "$(SIM_EXEC) $(SIM_OPTS)"; \
	$(SIM_EXEC) $(SIM_OPTS); \
	SIM_RC=$$?; \
	if [ "$(COV)" = "1" ] && [ -e "$(COV_DIR)/uvs.cdb" ]; then \
		rm -rf $(COV_DIR)/$(RUN_TAG)/uvs.cdb; \
		mv -f $(COV_DIR)/uvs.cdb $(COV_DIR)/$(RUN_TAG)/uvs.cdb; \
	fi; \
	exit $$SIM_RC

# 一次编译，按 REGRESS_TCS x REGRESS_SEEDS 执行多用例多种子回归
regress:
	@$(MAKE) --no-print-directory comp \
		WAVE="$(REGRESS_WAVE)" \
		COV="$(REGRESS_COV)" \
		DEFINES="$(DEFINES)" \
		INC_DIRS="$(INC_DIRS)"
	@SUMMARY_LOG="$(LOG_DIR)/regress_summary.log"; \
	: > "$$SUMMARY_LOG"; \
	PASS_CNT=0; FAIL_CNT=0; TOTAL_CNT=0; \
	echo "========================================================================" | tee -a "$$SUMMARY_LOG"; \
	echo "  DUT: $(TOP) | UVS 回归开始 (WAVE=$(REGRESS_WAVE), COV=$(REGRESS_COV))" | tee -a "$$SUMMARY_LOG"; \
	echo "========================================================================" | tee -a "$$SUMMARY_LOG"; \
	for tc in $(REGRESS_TCS); do \
		for sd in $(REGRESS_SEEDS); do \
			TOTAL_CNT=$$((TOTAL_CNT + 1)); \
			echo ">>> [$$TOTAL_CNT] Running TC=$$tc SEED=$$sd TXN_NUM=$(strip $(TXN_NUM))"; \
			rm -f "$(LOG_DIR)/sim_$${tc}_$${sd}.log" "$(LOG_DIR)/regress_$${tc}_$${sd}.bins" || exit 1; \
			$(MAKE) --no-print-directory sim \
				TC="$$tc" REGRESS_BINS=1 \
				SEED="$$sd" \
				TXN_NUM="$(strip $(TXN_NUM))" \
				WAVE="$(REGRESS_WAVE)" \
				COV="$(REGRESS_COV)"; \
			RC=$$?; \
			LOG_FILE="$(LOG_DIR)/sim_$${tc}_$${sd}.log"; \
			if [ ! -s "$$LOG_FILE" ]; then STATUS=ERROR; \
			elif grep -Eq 'WATCHDOG TIMEOUT|DRAIN TIMEOUT' "$$LOG_FILE"; then STATUS=TIMEOUT; \
			elif grep -Eq '$(FAIL_PATTERN)|SIMULATION FAIL' "$$LOG_FILE"; then STATUS=FAIL; \
			elif [ $$RC -ne 0 ]; then STATUS=ERROR; \
			elif grep -q 'BYPASS_SCB UNCHECKED' "$$LOG_FILE"; then STATUS=UNCHECKED; \
			elif [ "$$(grep -Ec '\[TB_TOP\] SIMULATION PASS +[|]' "$$LOG_FILE")" = 1 ]; then STATUS=PASS; \
			else STATUS=ERROR; fi; \
			if [ "$$STATUS" = PASS ]; then PASS_CNT=$$((PASS_CNT+1)); else FAIL_CNT=$$((FAIL_CNT+1)); fi; \
			printf "  %-24s SEED=%-10s : %s\n" "$$tc" "$$sd" "$$STATUS" | tee -a "$$SUMMARY_LOG"; \
		done; \
	done; \
	echo "========================================================================" | tee -a "$$SUMMARY_LOG"; \
	echo "  回归汇总: Total=$$TOTAL_CNT, PASS=$$PASS_CNT, FAIL=$$FAIL_CNT" | tee -a "$$SUMMARY_LOG"; \
	echo "  报告路径: $$SUMMARY_LOG" | tee -a "$$SUMMARY_LOG"; \
	echo "========================================================================" | tee -a "$$SUMMARY_LOG"; \
	if [ $$TOTAL_CNT -eq 0 ] || [ $$FAIL_CNT -ne 0 ]; then exit 1; fi

report:
	$(PYTHON) uvs_tools.py report "$(LOG_DIR)"

gui:
	@DB_PATH=$$(find . -maxdepth 1 -name '*.db' | head -n 1); \
	if [ -z "$$DB_PATH" ] || [ ! -e "$(WAVE_FILE)" ]; then \
		echo "Error: 未找到设计库 (*.ddb) 或波形 ($(WAVE_FILE))"; \
		echo "提示: 请先执行 make all TC=$(TC_CLEAN) SEED=$(SEED_CLEAN) WAVE=1"; \
		exit 1; \
	fi; \
	$(UVD) -d $$DB_PATH -u $(WAVE_FILE) &

cov_gui:
	@COV_PATH="$(COV_DIR)/$(RUN_TAG)/uvs.cdb"; \
	if [ ! -e "$$COV_PATH" ]; then \
		echo "Error: 未找到覆盖率数据库 ($$COV_PATH)"; \
		echo "提示: 请先执行 make all TC=$(TC_CLEAN) SEED=$(SEED_CLEAN) COV=1"; \
		exit 1; \
	fi; \
	$(UVD) -ucdb $$COV_PATH &

# 仅清理工具产物
clean:
	@rm -f ./.uvs-key ./log/report.html ./log/regress_*.bins ./uvsim ./log/comp.log ./log/sim_*.log ./log/regress_summary.log ./wave/wave_*.usdb
	@rm -rf ./cov/uvs.cdb ./cov/.comp_base.cdb ./cov/*/uvs.cdb
