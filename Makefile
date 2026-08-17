CC       ?= gcc
AR       ?= ar
RANLIB   ?= ranlib

BUILD_DIR ?= build
OBJ_DIR   ?= $(BUILD_DIR)/obj
BIN_DIR   ?= $(BUILD_DIR)/bin
LIB_DIR   ?= lib
PREFIX    ?= dist

CSTD    ?= -std=c11
WARN    ?= -Wall -Wextra
OPT     ?= -O2
DEBUG   ?= -g
CFLAGS  ?= $(OPT) $(DEBUG) $(WARN) $(CSTD)
CPPFLAGS += -Iinclude
LDLIBS   += -lm
ARFLAGS   = rcs
DEPFLAGS ?= -MMD -MP

ifeq ($(OS),Windows_NT)
EXEEXT := .exe
MKDIR_P = if not exist "$(subst /,\,$(1))" mkdir "$(subst /,\,$(1))"
RM_RF   = if exist "$(subst /,\,$(1))" rmdir /S /Q "$(subst /,\,$(1))"
COPY_F  = copy /Y "$(subst /,\,$(1))" "$(subst /,\,$(2))" >NUL
else
EXEEXT :=
MKDIR_P = mkdir -p "$(1)"
RM_RF   = rm -rf "$(1)"
COPY_F  = cp "$(1)" "$(2)"
endif

PUBLIC_HEADERS := $(wildcard include/*.h)

NLT_CORE_SRCS := \
	src/rank_select.c \
	src/nlt_intvector.c \
	src/nlt_config.c \
	src/nlt_trie.c \
	src/nlt_trie_query.c

NLT_LEVELDB_SRCS := \
	src/nlt_leveldb_index.c \
	src/nlt_fullkv_store.c

NLT_SRCS := $(NLT_CORE_SRCS) $(NLT_LEVELDB_SRCS)

CORE_OBJS := $(patsubst %.c,$(OBJ_DIR)/%.o,$(NLT_CORE_SRCS))
NLT_OBJS  := $(patsubst %.c,$(OBJ_DIR)/%.o,$(NLT_SRCS))

NLT_CORE_LIB := $(LIB_DIR)/libnestloudstrie_core.a
NLT_LIB      := $(LIB_DIR)/libnestloudstrie.a

UNITY_SRC := test/unity/unity.c
UNITY_OBJ := $(OBJ_DIR)/test/unity/unity.o

UNIT_TEST_SRCS := \
	test/unit/test_intvector.c \
	test/unit/test_rank_select.c \
	test/unit/test_nlt_trie_build_dump.c \
	test/unit/test_nlt_trie_query.c \
	test/unit/test_nlt_fullkv_store.c \
	test/unit/test_nlt_leveldb_index.c \
	test/unit/test_nlt_leveldb_public_header.c \
	test/unit/test_nlt_core_compress.c

TEST_CPPFLAGS := $(CPPFLAGS) -Itest/unity

TEST_INTVECTOR       := $(BIN_DIR)/test_intvector$(EXEEXT)
TEST_RANK_SELECT     := $(BIN_DIR)/test_rank_select$(EXEEXT)
TEST_TRIE_BUILD_DUMP := $(BIN_DIR)/test_nlt_trie_build_dump$(EXEEXT)
TEST_TRIE_QUERY      := $(BIN_DIR)/test_nlt_trie_query$(EXEEXT)
TEST_FULLKV_STORE    := $(BIN_DIR)/test_nlt_fullkv_store$(EXEEXT)
TEST_LEVELDB_INDEX   := $(BIN_DIR)/test_nlt_leveldb_index$(EXEEXT)
TEST_LEVELDB_PUBLIC  := $(BIN_DIR)/test_nlt_leveldb_public_header$(EXEEXT)
TEST_CORE_COMPRESS   := $(BIN_DIR)/test_nlt_core_compress$(EXEEXT)
UNIT_BINS := \
	$(TEST_INTVECTOR) \
	$(TEST_RANK_SELECT) \
	$(TEST_TRIE_BUILD_DUMP) \
	$(TEST_TRIE_QUERY) \
	$(TEST_FULLKV_STORE) \
	$(TEST_LEVELDB_INDEX) \
	$(TEST_LEVELDB_PUBLIC) \
	$(TEST_CORE_COMPRESS)

ALL_OBJS := \
	$(NLT_OBJS) \
	$(UNITY_OBJ) \
	$(patsubst %.c,$(OBJ_DIR)/%.o,$(UNIT_TEST_SRCS))

.PHONY: all lib core-lib leveldb-lib test unit check syntax install leveldb-flags clean help

all: lib

lib: $(NLT_LIB)

core-lib: $(NLT_CORE_LIB)

leveldb-lib: $(NLT_LIB)

$(NLT_CORE_LIB): $(CORE_OBJS)
	@$(call MKDIR_P,$(@D))
	$(AR) $(ARFLAGS) $@ $^
	$(RANLIB) $@

$(NLT_LIB): $(NLT_OBJS)
	@$(call MKDIR_P,$(@D))
	$(AR) $(ARFLAGS) $@ $^
	$(RANLIB) $@

$(OBJ_DIR)/test/%.o: test/%.c $(PUBLIC_HEADERS)
	@$(call MKDIR_P,$(@D))
	$(CC) $(TEST_CPPFLAGS) $(DEPFLAGS) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/%.o: %.c $(PUBLIC_HEADERS)
	@$(call MKDIR_P,$(@D))
	$(CC) $(CPPFLAGS) $(DEPFLAGS) $(CFLAGS) -c $< -o $@

$(TEST_INTVECTOR): $(OBJ_DIR)/test/unit/test_intvector.o $(UNITY_OBJ) $(NLT_LIB)
	@$(call MKDIR_P,$(@D))
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(TEST_RANK_SELECT): $(OBJ_DIR)/test/unit/test_rank_select.o $(UNITY_OBJ) $(NLT_LIB)
	@$(call MKDIR_P,$(@D))
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(TEST_TRIE_BUILD_DUMP): $(OBJ_DIR)/test/unit/test_nlt_trie_build_dump.o $(UNITY_OBJ) $(NLT_LIB)
	@$(call MKDIR_P,$(@D))
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(TEST_TRIE_QUERY): $(OBJ_DIR)/test/unit/test_nlt_trie_query.o $(NLT_LIB)
	@$(call MKDIR_P,$(@D))
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(TEST_FULLKV_STORE): $(OBJ_DIR)/test/unit/test_nlt_fullkv_store.o $(UNITY_OBJ) $(NLT_LIB)
	@$(call MKDIR_P,$(@D))
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(TEST_LEVELDB_INDEX): $(OBJ_DIR)/test/unit/test_nlt_leveldb_index.o $(UNITY_OBJ) $(NLT_LIB)
	@$(call MKDIR_P,$(@D))
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(TEST_LEVELDB_PUBLIC): $(OBJ_DIR)/test/unit/test_nlt_leveldb_public_header.o $(UNITY_OBJ) $(NLT_LIB)
	@$(call MKDIR_P,$(@D))
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(TEST_CORE_COMPRESS): $(OBJ_DIR)/test/unit/test_nlt_core_compress.o $(UNITY_OBJ) $(NLT_LIB)
	@$(call MKDIR_P,$(@D))
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

unit: $(UNIT_BINS)
	@echo Running unit tests...
	$(TEST_INTVECTOR)
	$(TEST_RANK_SELECT)
	$(TEST_TRIE_BUILD_DUMP)
	$(TEST_TRIE_QUERY)
	$(TEST_FULLKV_STORE)
	$(TEST_LEVELDB_INDEX)
	$(TEST_LEVELDB_PUBLIC)
	$(TEST_CORE_COMPRESS)

test: unit

check: syntax test

syntax:
	$(CC) $(TEST_CPPFLAGS) $(CFLAGS) -fsyntax-only $(NLT_SRCS) $(UNITY_SRC) $(UNIT_TEST_SRCS)

INSTALL_HEADERS := $(patsubst include/%,$(PREFIX)/include/%,$(PUBLIC_HEADERS))

install: $(NLT_LIB) $(INSTALL_HEADERS)
	@$(call MKDIR_P,$(PREFIX)/lib)
	@$(call COPY_F,$(NLT_LIB),$(PREFIX)/lib/$(notdir $(NLT_LIB)))
	@echo Installed headers and library under $(PREFIX)

$(PREFIX)/include/%.h: include/%.h
	@$(call MKDIR_P,$(@D))
	@$(call COPY_F,$<,$@)

leveldb-flags: $(NLT_LIB)
	@echo Include path: $(abspath include)
	@echo Static library: $(abspath $(NLT_LIB))
	@echo Example CFLAGS: -I$(abspath include)
	@echo Example LDLIBS: $(abspath $(NLT_LIB)) -lm

clean:
	@$(call RM_RF,$(BUILD_DIR))
	@$(call RM_RF,$(LIB_DIR))

help:
	@echo Targets:
	@echo   all / lib        build lib/libnestloudstrie.a
	@echo   core-lib         build lib/libnestloudstrie_core.a
	@echo   leveldb-lib      build the LevelDB-ready C ABI library
	@echo   test             build and run unit tests
	@echo   syntax           run gcc syntax checking
	@echo   check            run syntax and unit tests
	@echo   install          copy headers and library to PREFIX, default dist
	@echo   leveldb-flags    print include and link flags for LevelDB
	@echo   clean            remove build and lib outputs

-include $(ALL_OBJS:.o=.d)
