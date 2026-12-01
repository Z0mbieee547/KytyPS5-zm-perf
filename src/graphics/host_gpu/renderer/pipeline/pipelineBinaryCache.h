#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "graphics/host_gpu/graphicContext.h"

namespace Libs::Graphics::PipelineBinaryCache {
inline constexpr uint32_t kMagic = 0x3142504Bu; // "KPB1"

inline bool AsyncWriteEnabled() {
	static const bool enabled = [] {
		const char* v = std::getenv("KYTY_ASYNC_PIPELINE_BINARY_WRITE");
		return v == nullptr || v[0] != '0';
	}();
	return enabled;
}

inline void WritePayloadToDisk(const std::filesystem::path& path, const std::vector<uint8_t>& payload,
                               uint64_t hash, size_t bytes, double ms, bool async_mode) {
	static std::atomic<uint64_t> tmp_seq {0};
	const uint64_t seq = tmp_seq.fetch_add(1, std::memory_order_relaxed);
	const auto tmp = path.string() + ".tmp." + std::to_string(seq);
	std::FILE* f = std::fopen(tmp.c_str(), "wb");
	bool ok = (f != nullptr);
	if (ok) {
		ok = payload.empty() || std::fwrite(payload.data(), 1, payload.size(), f) == payload.size();
		if (std::fclose(f) != 0) ok = false;
	}
	std::error_code ec;
	if (ok) {
		std::filesystem::rename(tmp, path, ec);
		if (ec) {
			std::filesystem::remove(tmp, ec);
		} else if (ms >= 200.0) {
			std::fprintf(stderr, "PIPELINE_BINARY saved cs=0x%016llx bytes=%zu compile_ms=%.0f async=%d\n",
			             static_cast<unsigned long long>(hash), bytes, ms, async_mode ? 1 : 0);
			std::fflush(stderr);
		}
	} else {
		std::filesystem::remove(tmp, ec);
	}
}

struct WriteJob {
	std::filesystem::path path;
	std::vector<uint8_t>  payload;
	uint64_t              hash  = 0;
	size_t                bytes = 0;
	double                ms    = 0.0;
};

class AsyncWriter {
public:
	~AsyncWriter() {
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_stop = true;
		}
		m_cv.notify_all();
		if (m_thread.joinable()) m_thread.join();
	}

	void Enqueue(WriteJob&& job) {
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			if (m_stop) return;
			if (!m_thread.joinable()) m_thread = std::thread([this] { WorkerLoop(); });
			for (auto& existing: m_queue) {
				if (existing.path == job.path) { existing = std::move(job); return; }
			}
			m_queue.push_back(std::move(job));
		}
		m_cv.notify_one();
	}

	void Flush() {
		std::unique_lock<std::mutex> lock(m_mutex);
		m_idle_cv.wait(lock, [this] { return m_queue.empty() && !m_writing; });
	}

private:
	void WorkerLoop() {
		for (;;) {
			WriteJob job;
			{
				std::unique_lock<std::mutex> lock(m_mutex);
				m_cv.wait(lock, [this] { return m_stop || !m_queue.empty(); });
				if (m_queue.empty()) {
					if (m_stop) break;
					continue;
				}
				job = std::move(m_queue.front());
				m_queue.pop_front();
				m_writing = true;
			}
			WritePayloadToDisk(job.path, job.payload, job.hash, job.bytes, job.ms, true);
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				m_writing = false;
				if (m_queue.empty()) m_idle_cv.notify_all();
			}
		}
	}

	std::mutex              m_mutex;
	std::condition_variable m_cv;
	std::condition_variable m_idle_cv;
	std::deque<WriteJob>    m_queue;
	std::thread             m_thread;
	bool                    m_writing = false;
	bool                    m_stop    = false;
};

inline AsyncWriter& Writer() {
	static AsyncWriter instance;
	return instance;
}

inline void Flush() {
	Writer().Flush();
}

inline std::filesystem::path FilePath(const vk::PipelineBinaryKeyKHR& key) {
	static std::once_flag once;
	static const std::filesystem::path dir = std::filesystem::path("_PipelineCache") / "binaries";
	std::call_once(once, [] { std::error_code ec; std::filesystem::create_directories(dir, ec); });
	static constexpr char hex[] = "0123456789abcdef";
	const size_t n = std::min<size_t>(key.keySize, VK_MAX_PIPELINE_BINARY_KEY_SIZE_KHR);
	std::string name;
	name.reserve(n * 2 + 6);
	for (size_t i = 0; i < n; ++i) {
		name.push_back(hex[key.key[i] >> 4]);
		name.push_back(hex[key.key[i] & 0xFu]);
	}
	name += ".vkbin";
	return dir / name;
}

inline bool TryLoadCompute(GraphicContext& graphics, const vk::ComputePipelineCreateInfo& base_info,
                           const vk::PipelineBinaryKeyKHR& key, vk::Pipeline& out_pipe) {
	const auto path = FilePath(key);
	std::error_code ec;
	if (!std::filesystem::exists(path, ec)) return false;
	std::FILE* f = std::fopen(path.string().c_str(), "rb");
	if (!f) return false;
	uint32_t magic = 0, count = 0;
	bool ok = std::fread(&magic, 4, 1, f) == 1 && magic == kMagic &&
	          std::fread(&count, 4, 1, f) == 1 && count > 0 && count <= 64;
	std::vector<vk::PipelineBinaryKeyKHR> keys;
	std::vector<std::vector<uint8_t>> blobs;
	std::vector<vk::PipelineBinaryDataKHR> descs;
	if (ok) {
		keys.resize(count); blobs.resize(count); descs.resize(count);
		for (uint32_t i = 0; i < count; ++i) {
			uint32_t ks = 0; uint64_t ds = 0;
			if (std::fread(&ks, 4, 1, f) != 1 || ks > VK_MAX_PIPELINE_BINARY_KEY_SIZE_KHR) { ok = false; break; }
			keys[i].keySize = ks;
			if (ks > 0 && std::fread(keys[i].key.data(), 1, ks, f) != ks) { ok = false; break; }
			if (std::fread(&ds, 8, 1, f) != 1 || ds == 0 || ds > (256ull << 20)) { ok = false; break; }
			blobs[i].resize(static_cast<size_t>(ds));
			if (std::fread(blobs[i].data(), 1, blobs[i].size(), f) != blobs[i].size()) { ok = false; break; }
			descs[i].dataSize = blobs[i].size(); descs[i].pData = blobs[i].data();
		}
	}
	std::fclose(f);
	if (!ok) { std::filesystem::remove(path, ec); return false; }
	vk::PipelineBinaryKeysAndDataKHR kd {}; kd.binaryCount = count; kd.pPipelineBinaryKeys = keys.data(); kd.pPipelineBinaryData = descs.data();
	vk::PipelineBinaryCreateInfoKHR bci {}; bci.pKeysAndDataInfo = &kd;
	std::vector<vk::PipelineBinaryKHR> handles(count, nullptr);
	vk::PipelineBinaryHandlesInfoKHR hi {}; hi.pipelineBinaryCount = count; hi.pPipelineBinaries = handles.data();
	if (graphics.device.createPipelineBinariesKHR(&bci, nullptr, &hi) != vk::Result::eSuccess) {
		for (auto h: handles) if (h) graphics.device.destroyPipelineBinaryKHR(h, nullptr);
		std::filesystem::remove(path, ec);
		return false;
	}
	vk::PipelineBinaryInfoKHR bi {};
	bi.binaryCount = hi.pipelineBinaryCount;
	bi.pPipelineBinaries = handles.data();
	bi.pNext = const_cast<void*>(base_info.pNext);
	vk::ComputePipelineCreateInfo li = base_info;
	li.pNext = &bi;
	auto res = graphics.device.createComputePipelines(nullptr, 1, &li, nullptr, &out_pipe);
	for (auto h: handles) if (h) graphics.device.destroyPipelineBinaryKHR(h, nullptr);
	if (res == vk::Result::eSuccess && out_pipe != nullptr) return true;
	out_pipe = nullptr;
	std::filesystem::remove(path, ec);
	return false;
}

inline void SaveCompute(GraphicContext& graphics, vk::Pipeline pipe,
                        const vk::PipelineBinaryKeyKHR& key, uint64_t hash, double ms) {
	// Keep all Vulkan pipeline-binary handle calls on the calling thread; only serialized bytes go to the writer thread.
	vk::PipelineBinaryCreateInfoKHR bci {}; bci.pipeline = pipe;
	vk::PipelineBinaryHandlesInfoKHR hi {};
	auto res = graphics.device.createPipelineBinariesKHR(&bci, nullptr, &hi);
	if (res != vk::Result::eSuccess || hi.pipelineBinaryCount == 0) {
		vk::ReleaseCapturedPipelineDataInfoKHR rel {}; rel.pipeline = pipe;
		(void)graphics.device.releaseCapturedPipelineDataKHR(&rel, nullptr);
		return;
	}
	std::vector<vk::PipelineBinaryKHR> handles(hi.pipelineBinaryCount, nullptr);
	hi.pPipelineBinaries = handles.data();
	res = graphics.device.createPipelineBinariesKHR(&bci, nullptr, &hi);
	vk::ReleaseCapturedPipelineDataInfoKHR rel {}; rel.pipeline = pipe;
	(void)graphics.device.releaseCapturedPipelineDataKHR(&rel, nullptr);
	if (res != vk::Result::eSuccess) {
		for (auto h: handles) if (h) graphics.device.destroyPipelineBinaryKHR(h, nullptr);
		return;
	}

	std::vector<uint8_t> payload;
	auto append_raw = [&payload](const void* data, size_t n) {
		if (n == 0) return;
		const size_t off = payload.size();
		payload.resize(off + n);
		std::memcpy(payload.data() + off, data, n);
	};

	const uint32_t magic = kMagic;
	const uint32_t count = hi.pipelineBinaryCount;
	append_raw(&magic, sizeof(magic));
	append_raw(&count, sizeof(count));

	bool ok = true;
	size_t bytes = 0;
	for (uint32_t i = 0; i < count; ++i) {
		vk::PipelineBinaryDataInfoKHR di {}; di.pipelineBinary = handles[i];
		vk::PipelineBinaryKeyKHR bk {}; size_t ds = 0;
		if (graphics.device.getPipelineBinaryDataKHR(&di, &bk, &ds, nullptr) != vk::Result::eSuccess || ds == 0) {
			ok = false; break;
		}
		const uint32_t ks = bk.keySize;
		const uint64_t ds64 = ds;
		append_raw(&ks, sizeof(ks));
		append_raw(bk.key.data(), ks);
		append_raw(&ds64, sizeof(ds64));
		const size_t data_off = payload.size();
		payload.resize(data_off + ds);
		if (graphics.device.getPipelineBinaryDataKHR(&di, &bk, &ds, payload.data() + data_off) != vk::Result::eSuccess) {
			ok = false; break;
		}
		bytes += ds;
	}
	for (auto h: handles) if (h) graphics.device.destroyPipelineBinaryKHR(h, nullptr);
	if (!ok || payload.empty()) return;

	const auto path = FilePath(key);
	if (AsyncWriteEnabled()) {
		Writer().Enqueue(WriteJob {path, std::move(payload), hash, bytes, ms});
	} else {
		WritePayloadToDisk(path, payload, hash, bytes, ms, false);
	}
}

} // namespace Libs::Graphics::PipelineBinaryCache
