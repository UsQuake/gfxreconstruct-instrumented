#pragma once
#include <stdint.h>

#define MAX_SHADERS 4096
#define SHM_COVERAGE_NAME "/fuzzer_coverage"

// 레이어가 마스터에게 넘겨줄 1회용(Iteration) 셰이더 결과
typedef struct {
    uint64_t shader_hash;
    uint32_t call_count;
} ShaderCoverageEntry;

// 공유 메모리 맵
typedef struct {
    uint32_t total_unique_shaders;
    ShaderCoverageEntry entries[MAX_SHADERS];
} SharedCoverageMap;
