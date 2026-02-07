#include <AlgebraicEffect/AlgebraicEffect.h>

#include <cstddef>
#include <fstream>
#include <print>
#include <vector>

using namespace AlgebraicEffect;

namespace
{
	struct ReadFileEffect
	{
		std::string filename;
	};

	struct GetAnswerEffect
	{
	};
} // namespace

template <>
struct EffectTraits<ReadFileEffect>
{
	using ResultType = std::vector<std::byte>;
};

template <>
struct EffectTraits<GetAnswerEffect>
{
	using ResultType = int;
};

namespace
{
	EffectExecutor<int, ReadFileEffect> TestEffect()
	{
		const auto content = co_yield ReadFileEffect{ "CMakeLists.txt" };
		co_return static_cast<int>(content.size());
	}

	EffectExecutor<int, ReadFileEffect, GetAnswerEffect> TestNestedEffect()
	{
		const auto content = co_await TestEffect();
		co_return content + (co_yield GetAnswerEffect{});
	}

	// 以下代码无法通过编译，并且在 IDE 即可检查到错误
	// EffectExecutor<int, GetAnswerEffect> TestErrorEffect()
	// {
	// 	const auto content = co_await TestNestedEffect();
	// 	co_return content;
	// }
} // namespace

int main()
{
	const auto result = TestEffect()([](ReadFileEffect const& effect) {
		std::ifstream file(effect.filename, std::ios_base::binary | std::ios_base::ate);
		if (!file)
		{
			throw std::runtime_error("Failed to open the file: " + effect.filename);
		}
		std::vector<std::byte> fileContent(file.tellg());
		file.seekg(0, std::ios_base::beg);
		file.read(reinterpret_cast<char*>(fileContent.data()), fileContent.size());
		return fileContent;
	});
	std::println("Result is {}", result);
	try
	{
		TestEffect()([](ReadFileEffect const& effect) -> std::vector<std::byte> {
			throw std::runtime_error("Simulated error while handling the effect");
		});
	}
	catch (const std::exception& ex)
	{
		std::println("Caught exception: {}", ex.what());
	}
	const auto nestedResult = TestNestedEffect()([](Effect auto const& effect) {
		if constexpr (std::same_as<std::decay_t<decltype(effect)>, GetAnswerEffect>)
		{
			return 42;
		}
		else
		{
			static_assert(std::same_as<std::decay_t<decltype(effect)>, ReadFileEffect>);
			std::ifstream file(effect.filename, std::ios_base::binary | std::ios_base::ate);
			if (!file)
			{
				throw std::runtime_error("Failed to open the file: " + effect.filename);
			}
			std::vector<std::byte> fileContent(file.tellg());
			file.seekg(0, std::ios_base::beg);
			file.read(reinterpret_cast<char*>(fileContent.data()), fileContent.size());
			return fileContent;
		}
	});
	std::println("Nested result is {}", nestedResult);
	// 以下代码无法通过编译，并且在 IDE 即可检查到错误
	// const auto errorResult = TestErrorEffect()([](GetAnswerEffect const&) -> int {
	// 	throw std::runtime_error("Simulated error in nested effect");
	// });
}
