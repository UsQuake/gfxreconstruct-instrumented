#pragma once

#include <vulkan/vulkan.h>
#include <thread>
#include <chrono>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unordered_map>
#include <unordered_set>
#include <mutex>
#include <vector>
#include <cstring>
#include <cstdio>  // 👈 FILE 구조체 사용을 위해 추가
#include "shared_coverage.h"

extern "C" void GFXRSetTrimmingState(bool trimming_enabled);

// FNV-1a 64bit 해시 함수
inline uint64_t CalculateSPIRVHash(const uint32_t* code, size_t size_bytes) {
    uint64_t hash = 0xcbf29ce484222325ULL;
    for (size_t i = 0; i < size_bytes / 4; ++i) {
        hash ^= code[i]; hash *= 0x100000001b3ULL;
    }
    return hash;
}

class FuzzingPipeline {
private:
	bool is_running = false;
	std::thread worker_thread;
	const char* START_CMD = "/dev/shm/fuzzer_start";
	const char* STOP_CMD  = "/dev/shm/fuzzer_stop";

	int shm_fd = -1;
	SharedCoverageMap* shared_cov = nullptr;

	std::unordered_map<uint64_t, uint64_t> shader_module_to_hash;
	std::unordered_map<uint64_t, std::vector<uint64_t>> pipeline_to_shaders;
	std::unordered_map<uint64_t, std::vector<uint64_t>> pipeline_to_libraries;
	std::unordered_map<uint64_t, uint64_t> cb_to_current_pipeline;
	std::unordered_map<uint64_t, std::vector<uint64_t>> cb_recorded_shaders;
	std::unordered_map<uint64_t, uint32_t> current_coverage;
	std::mutex cov_mutex;

	FILE* log_file = nullptr;

	FuzzingPipeline() {
		shm_fd = shm_open(SHM_COVERAGE_NAME, O_CREAT | O_RDWR, 0666);
        	ftruncate(shm_fd, sizeof(SharedCoverageMap));
        	shared_cov = (SharedCoverageMap*)mmap(NULL, sizeof(SharedCoverageMap), PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0);
        	memset(shared_cov, 0, sizeof(SharedCoverageMap));
        	log_file = fopen("/dev/shm/layer_debug.log", "w");
    	}

public:
void RegisterPipelineDirectHashes(uint64_t pipeline_handle,
                                  const std::vector<uint64_t>& shader_hashes)
{
    std::lock_guard<std::mutex> lock(cov_mutex);

    std::vector<uint64_t> hashes;
    std::unordered_set<uint64_t> seen;

    for (uint64_t h : shader_hashes)
    {
        if (h != 0 && seen.insert(h).second)
        {
            hashes.push_back(h);
        }
    }

    if (hashes.empty())
    {
        if (log_file)
        {
            fprintf(log_file,
                    "[PIPE-DROP-ZERO-DIRECT-HASH] pipeline=0x%lx\n",
                    pipeline_handle);
            fflush(log_file);
        }
        return;
    }

    pipeline_to_shaders[pipeline_handle] = std::move(hashes);

    if (log_file)
    {
        fprintf(log_file,
                "[PIPE-STORED-DIRECT-HASH] pipeline=0x%lx shaders=%zu total_pipes=%zu\n",
                pipeline_handle,
                pipeline_to_shaders[pipeline_handle].size(),
                pipeline_to_shaders.size());
        fflush(log_file);
    }
}

static uint64_t CalculateSPIRVHashPublic(const uint32_t* code, size_t size_bytes)
{
    return CalculateSPIRVHash(code, size_bytes);
}

static const VkPipelineLibraryCreateInfoKHR* FindPipelineLibraryInfo(const void* pNext) {
	const VkBaseInStructure* cur = reinterpret_cast<const VkBaseInStructure*>(pNext);

	while (cur != nullptr) {
        	if (cur->sType == VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR) {
			return reinterpret_cast<const VkPipelineLibraryCreateInfoKHR*>(cur);
		}
        cur = cur->pNext;
	}

    return nullptr;
}

bool ResolvePipelineShadersLocked(uint64_t pipeline,
                                  std::vector<uint64_t>& out_hashes,
                                  std::unordered_set<uint64_t>& seen_pipelines,
                                  std::unordered_set<uint64_t>& seen_hashes)
{
    if (!seen_pipelines.insert(pipeline).second) {
        return false;
    }

    bool found_any = false;

    auto shader_it = pipeline_to_shaders.find(pipeline);
    if (shader_it != pipeline_to_shaders.end()) {
        for (uint64_t h : shader_it->second) {
            if (seen_hashes.insert(h).second) {
                out_hashes.push_back(h);
            }
            found_any = true;
        }
    }

    auto lib_it = pipeline_to_libraries.find(pipeline);
    if (lib_it != pipeline_to_libraries.end()) {
        for (uint64_t lib : lib_it->second) {
            if (ResolvePipelineShadersLocked(lib, out_hashes, seen_pipelines, seen_hashes)) {
                found_any = true;
            }
        }
    }

    return found_any;
}

void RegisterPipelineFromLibraries(uint64_t pipeline_handle,
                                   const std::vector<uint64_t>& library_pipelines)
{
    std::lock_guard<std::mutex> lock(cov_mutex);

    // 중요: shader가 당장 안 풀려도 dependency는 저장한다.
    pipeline_to_libraries[pipeline_handle] = library_pipelines;

    std::vector<uint64_t> hashes;
    std::unordered_set<uint64_t> seen_pipelines;
    std::unordered_set<uint64_t> seen_hashes;

    for (uint64_t lib : library_pipelines) {
        ResolvePipelineShadersLocked(lib, hashes, seen_pipelines, seen_hashes);
    }

    if (!hashes.empty()) {
        pipeline_to_shaders[pipeline_handle] = hashes;

        if (log_file) {
            fprintf(log_file,
                    "[PIPE-STORED-FROM-LIBS] pipeline=0x%lx shaders=%zu libs=%zu total_pipes=%zu total_libdeps=%zu\n",
                    pipeline_handle,
                    hashes.size(),
                    library_pipelines.size(),
                    pipeline_to_shaders.size(),
                    pipeline_to_libraries.size());
            fflush(log_file);
        }
    } else {
        if (log_file) {
            fprintf(log_file,
                    "[PIPE-LIB-DEPS-STORED-ZERO-RESOLVED] pipeline=0x%lx libs=%zu total_pipes=%zu total_libdeps=%zu\n",
                    pipeline_handle,
                    library_pipelines.size(),
                    pipeline_to_shaders.size(),
                    pipeline_to_libraries.size());
            fflush(log_file);
        }
    }
}

static FuzzingPipeline* Get() {
	static FuzzingPipeline instance;
	return &instance;
}
FILE* GetLogFile(){
	 return log_file;
}
// 1️⃣ 셰이더 모듈 등록 시점
void RegisterShader(uint64_t module_handle, const uint32_t* code, size_t size_bytes) {
	std::lock_guard<std::mutex> lock(cov_mutex);
	uint64_t hash = CalculateSPIRVHash(code, size_bytes);
	fprintf(log_file, "   [registered] 0x%lx\n", module_handle);
	shader_module_to_hash[module_handle] = hash;
}

// 2️⃣ 파이프라인 객체 매핑 시점
void RegisterPipeline(uint64_t pipeline_handle, const std::vector<uint64_t>& module_handles, const std::vector<uint64_t>& unwrapped_module_handles) {
	std::lock_guard<std::mutex> lock(cov_mutex);
	std::vector<uint64_t> hashes;
	std::unordered_set<uint64_t> seen_hashes;

	if (log_file) {
		fprintf(log_file,
		"[PIPE-ENTER] pipeline=0x%lx wrapped_modules=%zu unwrapped_modules=%zu registry=%zu\n",
		pipeline_handle,
                module_handles.size(),
                unwrapped_module_handles.size(),
                shader_module_to_hash.size());
	}

	auto try_add = [&](uint64_t mh, const char* tag) {
        auto it = shader_module_to_hash.find(mh);

        if (log_file) {
		fprintf(log_file,
                    "   [PIPE-LOOKUP-%s] module=0x%lx found=%d\n",
                    tag,
                    mh,
                    it != shader_module_to_hash.end());
        }

        if (it == shader_module_to_hash.end()) {
            return;
        }

        uint64_t hash = it->second;
        if (seen_hashes.insert(hash).second) {
            hashes.push_back(hash);
        }
    };

    for (uint64_t mh : unwrapped_module_handles) {
        try_add(mh, "UNWRAPPED");
    }

    for (uint64_t mh : module_handles) {
        try_add(mh, "WRAPPED");
    }

    if (hashes.empty()) {
        if (log_file) {
            fprintf(log_file,
                    "[PIPE-DROP-ZERO-SHADER] pipeline=0x%lx wrapped_modules=%zu unwrapped_modules=%zu registry=%zu\n",
                    pipeline_handle,
                    module_handles.size(),
                    unwrapped_module_handles.size(),
                    shader_module_to_hash.size());
            fflush(log_file);
        }
        return;
    }

    pipeline_to_shaders[pipeline_handle] = std::move(hashes);

    if (log_file) {
        fprintf(log_file,
                "[PIPE-STORED] pipeline=0x%lx shaders=%zu total_pipes=%zu\n",
                pipeline_handle,
                pipeline_to_shaders[pipeline_handle].size(),
                pipeline_to_shaders.size());
        fflush(log_file);
    }
}


void BindPipelineToCmd(uint64_t cb_handle, uint64_t pipeline_handle, VkPipelineBindPoint bind_point) {
	
	if (bind_point != VK_PIPELINE_BIND_POINT_GRAPHICS)
        	return;
        
	std::lock_guard<std::mutex> lock(cov_mutex);
	cb_to_current_pipeline[cb_handle] = pipeline_handle;
}

void RecordDrawCall(uint64_t cb_handle) {
    std::lock_guard<std::mutex> lock(cov_mutex);

    if (log_file) {
        fprintf(log_file,
                "[RECORD-DRAW-ENTER] cb=0x%lx cb_states=%zu pipes=%zu coverage=%zu\n",
                cb_handle,
                cb_to_current_pipeline.size(),
                pipeline_to_shaders.size(),
                current_coverage.size());
        fflush(log_file);
    }

    auto cb_it = cb_to_current_pipeline.find(cb_handle);
    if (cb_it == cb_to_current_pipeline.end()) {
        if (log_file) {
            fprintf(log_file, "[DRAW-NO-BIND] CB: 0x%lx\n", cb_handle);
            fflush(log_file);
        }
        return;
    }

    uint64_t pipeline_handle = cb_it->second;
    auto pipe_it = pipeline_to_shaders.find(pipeline_handle);

    if (log_file) {
        fprintf(log_file,
                "[DRAW-LOOKUP] cb=0x%lx pipeline=0x%lx found=%d shaders=%zu\n",
                cb_handle,
                pipeline_handle,
                pipe_it != pipeline_to_shaders.end(),
                pipe_it != pipeline_to_shaders.end() ? pipe_it->second.size() : 0);
        fflush(log_file);
    }

    if (pipe_it == pipeline_to_shaders.end() || pipe_it->second.empty()) {
        return;
    }

    for (uint64_t hash : pipe_it->second) {
        uint32_t new_count = ++current_coverage[hash];

        if (log_file) {
            fprintf(log_file,
                    "[DRAW-COVERED] cb=0x%lx pipeline=0x%lx hash=0x%lx count=%u\n",
                    cb_handle,
                    pipeline_handle,
                    hash,
                    new_count);
        }
    }

    if (log_file) fflush(log_file);
}

void FlushCoverage() {
	
	std::lock_guard<std::mutex> lock(cov_mutex);
        uint32_t idx = 0;
        
	for (const auto& pair : current_coverage) {
        	if (idx >= MAX_SHADERS) break;
        	shared_cov->entries[idx].shader_hash = pair.first;
        	shared_cov->entries[idx].call_count = pair.second;
		idx++;
        }
        shared_cov->total_unique_shaders = idx;
        
        if (log_file) {
            fprintf(log_file, "[🔄 FLUSH] 총 %u개의 유니크 셰이더 마스터 전송 완료\n", idx);
            fflush(log_file);
        }

        current_coverage.clear();
}

void Start() {
        
	if (is_running)
		return;

        is_running = true;
        worker_thread = std::thread([this]() {
            while (is_running) {
                if (access(START_CMD, F_OK) == 0) {
                    { std::lock_guard<std::mutex> lock(cov_mutex); current_coverage.clear(); }
                    GFXRSetTrimmingState(true); 
                    unlink(START_CMD); 
                }
                else if (access(STOP_CMD, F_OK) == 0) {
                    GFXRSetTrimmingState(false); 
                    FlushCoverage();
                    unlink(STOP_CMD); 
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        });
    }

~FuzzingPipeline() {
	if (log_file)
		fclose(log_file);
}
};
