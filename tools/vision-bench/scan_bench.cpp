// Brute-force cosine scan over N normalized vectors: fp16 storage (plain loop, single thread)
// and fp32 via Accelerate cblas_sgemv. Build: clang++ -O3 -std=c++20 -mcpu=native scan_bench.cpp -framework Accelerate
#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <numeric>
#include <random>
#include <vector>

static double ms(auto f, int reps) {
	std::vector<double> t;
	for (int r = 0; r < reps; ++r) {
		auto a = std::chrono::steady_clock::now(); f();
		t.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count());
	}
	std::sort(t.begin(), t.end()); return t[t.size() / 2];
}

int main() {
	for (int D : {384, 768, 1024}) for (int N : {10'000, 100'000, 1'000'000}) {
		std::mt19937 rng(1); std::normal_distribution<float> nd;
		std::vector<float> m32(size_t(N) * D), q(D), s(N);
		for (auto &v : m32) v = nd(rng);
		for (auto &v : q) v = nd(rng);
		std::vector<_Float16> m16(m32.begin(), m32.end());
		auto f16 = [&] {
			for (int i = 0; i < N; ++i) {
				const _Float16 *row = &m16[size_t(i) * D]; float acc = 0;
				for (int k = 0; k < D; ++k) acc += float(row[k]) * q[k];
				s[i] = acc;
			}
		};
		auto f32 = [&] { cblas_sgemv(CblasRowMajor, CblasNoTrans, N, D, 1.f, m32.data(), D, q.data(), 1, 0.f, s.data(), 1); };
		std::vector<int> idx(N);
		auto topk = [&] { std::iota(idx.begin(), idx.end(), 0);
			std::partial_sort(idx.begin(), idx.begin() + 100, idx.end(), [&](int a, int b) { return s[a] > s[b]; }); };
		int reps = N >= 1'000'000 ? 5 : 21;
		std::printf("D=%4d N=%8d  fp16 loop %8.2f ms   fp32 sgemv %8.2f ms   top-100 %6.2f ms   fp16 RAM %6.0f MB\n",
		            D, N, ms(f16, reps), ms(f32, reps), ms(topk, reps), N * D * 2 / 1e6);
	}
}
