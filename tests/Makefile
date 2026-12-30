# Tests of the firmware sources that run on a PC (Linux or WSL, needs g++ and make).
#   make test            from the repository folder, or make in this one
#   make effects         only one of them
#   make CORE=/other/core   tests of the sources of another version

ROOT  := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
CORE  ?= $(ROOT)/core
BUILD ?= $(ROOT)/tests/build

TESTS := wav_header audio_convert text_files file_browser file_ops recording_save project_save \
         ptfx_loader playback effects slices performance ansi

# Firmware sources each test is built from
SRC_wav_header     := source/wavHeaderReader.cpp FileManager/AudioDataUtilities.cpp
SRC_audio_convert  := FileManager/AudioDataUtilities.cpp
SRC_text_files     := source/SdTextFile.cpp source/SdPaths.cpp source/util_string.cpp
SRC_file_browser   := source/FileBrowser.cpp source/util_string.cpp
SRC_file_ops       := interface/fileManager/FileOpsWorker.cpp source/util_string.cpp
SRC_recording_save := FileManager/RecordingSave.cpp FileManager/FileManagerOperation.cpp
SRC_project_save   := FileManager/ProjectSave.cpp FileManager/FileManagerOperation.cpp
SRC_ptfx_loader    := effector/ptfx_loader.cpp
SRC_playback       := $(addprefix libs/Audio/play_memory,.cpp _single_shot.cpp _slice.cpp _beat_slice.cpp \
                        _loop_forward.cpp _loop_backward.cpp _loop_pingpong.cpp _granular.cpp \
                        _wavetable.cpp) libs/Audio/AudioStream.cpp
SRC_effects        := $(addprefix effector/,mtEffect.cpp mtDataCopyier.cpp complexStretch.cpp \
                        grainSearch.cpp stretchMethods.cpp mtSampleEditorEngine.cpp \
                        $(addprefix mtEffect,Timestretch.cpp Reverse.cpp Overdrive.cpp \
                        Compresor.cpp Limiter.cpp EQ.cpp Delay.cpp Normalizer.cpp \
                        WavetableSmoother.cpp FadeIn.cpp FadeOut.cpp Flanger.cpp Chorus.cpp Cut.cpp \
                        Amplifier.cpp Bitcrusher.cpp)) source/util_math.cpp
SRC_slices         := source/mtSliceDetector.cpp
SRC_performance    := interface/performanceMode/performanceEngine.cpp
SRC_ansi           := interface/infoViewer/AnsiRenderer.cpp

INCLUDES := -I$(ROOT)/tests/support $(addprefix -I$(CORE)/,include config source synth libs libs/Audio \
              libs/ElapsedMillis libs/SerialFlash libs/SPI libs/Audio/utility libs/FT812 libs/fonts \
              libs/NewDisplay interface effector FileManager Exporter AudioEngine libs/Audio/Polyverb \
              AudioEngine/ConstantValues AudioEngine/MasterEnhancer) \
            -I$(ROOT)/util/include -I$(ROOT)/util/3rdparty -I$(ROOT)/synth/include

# Asserts are on, and char is unsigned as on the device. A read or write out of range or other
# undefined behaviour ends the test with an error.
FLAGS := -O1 -g -w -MMD -MP -funsigned-char -fwrapv -DDEBUG -DAUDIO_NULL_IS_SILENCE=1 \
         -DF_CPU=180000000 -fno-pie -fno-strict-aliasing -ffunction-sections -fdata-sections \
         -fsanitize=address,undefined -fno-sanitize=alignment,vptr -fno-sanitize-recover=all \
         -include $(ROOT)/tests/support/host.h
# What a test does not use may be missing: calling it would crash the test
LINK  := -no-pie -fsanitize=address,undefined -Wl,--gc-sections -Wl,--unresolved-symbols=ignore-all

.PHONY: all clean $(TESTS)
all: $(TESTS)
	@echo "All tests passed: $(TESTS)"

define TEST_RULES
OBJ_$(1) := $$(addprefix $(BUILD)/core/,$$(SRC_$(1):.cpp=.o)) $(BUILD)/test_$(1).o $(BUILD)/blank_globals.o
$(BUILD)/$(1): $$(OBJ_$(1))
	@$(CXX) $(LINK) $$^ -o $$@
$(1): $(BUILD)/$(1)
	@echo "$(1)"
	@ASAN_OPTIONS=detect_leaks=0 $(BUILD)/$(1)
endef
$(foreach t,$(TESTS),$(eval $(call TEST_RULES,$(t))))

$(BUILD)/core/%.o: $(CORE)/%.cpp
	@mkdir -p $(dir $@)
	@$(CXX) -std=gnu++20 $(FLAGS) $(INCLUDES) -c $< -o $@
$(BUILD)/test_%.o: $(ROOT)/tests/test_%.cpp
	@mkdir -p $(dir $@)
	@$(CXX) -std=gnu++20 $(FLAGS) $(INCLUDES) -c $< -o $@
$(BUILD)/blank_globals.o: $(ROOT)/tests/support/blank_globals.c
	@mkdir -p $(dir $@)
	@$(CC) -O1 -w -fno-pie -fdata-sections -c $< -o $@

clean:
	rm -rf $(BUILD)

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)
