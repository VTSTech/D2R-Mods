// Compact SHA-256 (FIPS 180-4) for item snapshot fingerprints. No external
// dependencies: the plugin is fully static (a shared libstdc++ makes Windows
// refuse D2RLoader plugins with error 126).
#pragma once
#include <cstdint>
#include <cstring>
#include <string>

namespace ah {

class Sha256 {
public:
	Sha256() { Reset(); }

	void Reset() {
		state_[0] = 0x6a09e667; state_[1] = 0xbb67ae85; state_[2] = 0x3c6ef372; state_[3] = 0xa54ff53a;
		state_[4] = 0x510e527f; state_[5] = 0x9b05688c; state_[6] = 0x1f83d9ab; state_[7] = 0x5be0cd19;
		bitLen_ = 0;
		bufferUsed_ = 0;
	}

	void Update(const void* data, std::size_t size) {
		const std::uint8_t* bytes = static_cast<const std::uint8_t*>(data);
		bitLen_ += static_cast<std::uint64_t>(size) * 8U;
		while (size > 0) {
			const std::size_t take = (64 - bufferUsed_ < size) ? 64 - bufferUsed_ : size;
			std::memcpy(buffer_ + bufferUsed_, bytes, take);
			bufferUsed_ += take;
			bytes += take;
			size -= take;
			if (bufferUsed_ == 64) {
				Transform(buffer_);
				bufferUsed_ = 0;
			}
		}
	}

	std::string FinishHex() {
		std::uint8_t pad[72] {};
		const std::size_t padLen = (bufferUsed_ < 56) ? 64 - bufferUsed_ : 128 - bufferUsed_;
		pad[0] = 0x80;
		const std::uint64_t bits = bitLen_;
		for (int i = 0; i < 8; ++i) {
			pad[padLen - 1 - i] = static_cast<std::uint8_t>((bits >> (8 * i)) & 0xFF);
		}
		Update(pad, padLen);
		static const char* hex = "0123456789abcdef";
		std::string out;
		out.reserve(64);
		for (int i = 0; i < 8; ++i) {
			for (int shift = 24; shift >= 0; shift -= 8) {
				const std::uint8_t byte = static_cast<std::uint8_t>((state_[i] >> shift) & 0xFF);
				out.push_back(hex[byte >> 4]);
				out.push_back(hex[byte & 0xF]);
			}
		}
		return out;
	}

	static std::string Hex(const void* data, std::size_t size) {
		Sha256 hash;
		hash.Update(data, size);
		return hash.FinishHex();
	}

private:
	static std::uint32_t Rotr(std::uint32_t value, int bits) {
		return (value >> bits) | (value << (32 - bits));
	}

	void Transform(const std::uint8_t* chunk) {
		static const std::uint32_t k[64] = {
			0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
			0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
			0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
			0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
			0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
			0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
			0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
			0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
		};
		std::uint32_t w[64];
		for (int i = 0; i < 16; ++i) {
			w[i] = (static_cast<std::uint32_t>(chunk[i * 4]) << 24) | (static_cast<std::uint32_t>(chunk[i * 4 + 1]) << 16)
			     | (static_cast<std::uint32_t>(chunk[i * 4 + 2]) << 8) | static_cast<std::uint32_t>(chunk[i * 4 + 3]);
		}
		for (int i = 16; i < 64; ++i) {
			const std::uint32_t s0 = Rotr(w[i - 15], 7) ^ Rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
			const std::uint32_t s1 = Rotr(w[i - 2], 17) ^ Rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
			w[i] = w[i - 16] + s0 + w[i - 7] + s1;
		}
		std::uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
		std::uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
		for (int i = 0; i < 64; ++i) {
			const std::uint32_t s1 = Rotr(e, 6) ^ Rotr(e, 11) ^ Rotr(e, 25);
			const std::uint32_t ch = (e & f) ^ (~e & g);
			const std::uint32_t t1 = h + s1 + ch + k[i] + w[i];
			const std::uint32_t s0 = Rotr(a, 2) ^ Rotr(a, 13) ^ Rotr(a, 22);
			const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
			const std::uint32_t t2 = s0 + maj;
			h = g; g = f; f = e; e = d + t1;
			d = c; c = b; b = a; a = t1 + t2;
		}
		state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d;
		state_[4] += e; state_[5] += f; state_[6] += g; state_[7] += h;
	}

	std::uint32_t state_[8];
	std::uint64_t bitLen_;
	std::uint8_t  buffer_[64];
	std::size_t   bufferUsed_;
};

} // namespace ah
