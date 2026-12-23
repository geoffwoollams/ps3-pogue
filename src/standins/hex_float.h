// Takes the place of glslang's SPIRV/hex_float.h, which is under the Apache License 2.0.
// glslang uses it for one thing: to make a small floating point number of a float, cut off rather than rounded.
#pragma once
#include <cstdint>
#include <cstring>

namespace spvutils
{
	enum round_direction { kRoundToZero };

	// exponent and fraction bits
	template <int E, int F, bool Infinity>
	struct Small
	{
		std::uint32_t bits = 0;
		std::uint32_t get_value() const { return bits; }

		static Small from(float value)
		{
			std::uint32_t in = 0;
			std::memcpy(&in, &value, sizeof(in));
			const std::uint32_t sign = (in >> 31) << (E + F), top = (1u << E) - 1;
			const int exponent = static_cast<int>((in >> 23) & 255) - 127 + static_cast<int>(top >> 1);
			std::uint32_t fraction = in & 0x7fffff;
			if (((in >> 23) & 255) == 255 && fraction) // not a number
				return {sign | (top << F) | ((1u << F) - 1)};
			// E4M3 has no infinity, and uses the last exponent for numbers too
			if (exponent >= static_cast<int>(top) + (Infinity ? 0 : 1))
				return {sign | (top << F) | (Infinity ? 0 : (1u << F) - 1)};
			if (exponent > 0)
				return {sign | (static_cast<std::uint32_t>(exponent) << F) | (fraction >> (23 - F))};
			// too small for a leading one
			const int down = 24 - F - exponent;
			return {sign | (down > 24 ? 0 : (fraction | 0x800000) >> down)};
		}
	};
	using Float16 = Small<5, 10, true>;
	using FloatE5M2 = Small<5, 2, true>;
	using FloatE4M3 = Small<4, 3, false>;

	template <typename T>
	struct FloatProxy
	{
		T number{};
		FloatProxy() = default;
		FloatProxy(T value) : number(value) {}
		FloatProxy(int) {}
		T getAsFloat() const { return number; }
	};
	template <>
	struct FloatProxy<float>
	{
		float number;
		FloatProxy(float value) : number(value) {}
		float getAsFloat() const { return number; }
	};

	template <typename P>
	struct HexFloat
	{
		P held;
		template <typename T>
		explicit HexFloat(T value) : held(value) {}
		const P& value() const { return held; }

		template <typename T>
		void castTo(HexFloat<FloatProxy<T>>& other, round_direction) const { other.held.number = T::from(held.getAsFloat()); }
	};
}
