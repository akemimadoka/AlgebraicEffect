#ifndef ALGEBRAIC_EFFECT_H
#define ALGEBRAIC_EFFECT_H

#include <array>
#include <cassert>
#include <coroutine>
#include <limits>
#include <variant>

namespace AlgebraicEffect
{
	template <typename T>
	struct EffectTraits;

	template <typename T>
	concept Effect = requires { typename EffectTraits<T>::ResultType; };

	namespace Detail
	{
		template <std::size_t Current, std::size_t Fallback, typename Target, typename... Rest>
		struct FindFirstIndexTraitsImpl;

		template <std::size_t Current, std::size_t Fallback, typename Target, typename... Rest>
		struct FindFirstIndexTraitsImpl<Current, Fallback, Target, Target, Rest...>
		    : std::integral_constant<std::size_t, Current>
		{
		};

		template <std::size_t Current, std::size_t Fallback, typename Target, typename T,
		          typename... Rest>
		struct FindFirstIndexTraitsImpl<Current, Fallback, Target, T, Rest...>
		    : FindFirstIndexTraitsImpl<Current + 1, Fallback, Target, Rest...>
		{
		};

		template <std::size_t Current, std::size_t Fallback, typename Target>
		struct FindFirstIndexTraitsImpl<Current, Fallback, Target>
		    : std::integral_constant<std::size_t, Fallback>
		{
		};
	} // namespace Detail

	template <typename Target, std::size_t Fallback, typename... T>
	struct FindFirstIndexOrTraits : Detail::FindFirstIndexTraitsImpl<0, Fallback, Target, T...>
	{
	};

	template <typename Target, std::size_t Fallback, typename... T>
	inline constexpr auto FindFirstIndexOr = FindFirstIndexOrTraits<Target, Fallback, T...>::value;

	template <typename... T>
	struct TypeSequence
	{
		static constexpr auto Size = sizeof...(T);
	};

	template <typename TypeSeqA, typename TypeSeqB, std::size_t Fallback>
	struct TypeIndexMappingGenerator;

	template <typename... A, typename... B, std::size_t Fallback>
	struct TypeIndexMappingGenerator<TypeSequence<A...>, TypeSequence<B...>, Fallback>
	{
		using type = std::index_sequence<FindFirstIndexOr<A, Fallback, B...>...>;
	};

	// 生成 TypeSeqA 中每个类型在 TypeSeqB 中的索引映射，若不存在则为 Fallback
	template <std::size_t Fallback, typename... A, typename... B>
	constexpr auto GenerateTypeIndexMapping(TypeSequence<A...>, TypeSequence<B...>)
	{
		return std::array{ FindFirstIndexOr<A, Fallback, B...>... };
	}

	template <std::size_t MaxIndex>
	constexpr auto DispatchIndices(std::size_t index, auto&& receiver)
	{
		constexpr auto Dispatchers = [&]<std::size_t... Indices>(std::index_sequence<Indices...>) {
			return std::array{ +[](decltype(receiver)&& receiver) {
				return static_cast<decltype(receiver)&&>(receiver)(
				    std::integral_constant<std::size_t, Indices>{});
			}... };
		}(std::make_index_sequence<MaxIndex>{});
		return Dispatchers[index](static_cast<decltype(receiver)&&>(receiver));
	}

	template <typename Result, Effect... Effects>
	class EffectExecutor
	{
		static constexpr std::size_t InvalidIndex = std::numeric_limits<std::size_t>::max();

	public:
		struct promise_type;
		using HandleType = std::coroutine_handle<promise_type>;
		using ResultType = Result;
		using EffectsSequence = TypeSequence<Effects...>;

		struct promise_type
		{
			using ExecutorType = EffectExecutor;

			auto get_return_object()
			{
				return EffectExecutor{ HandleType::from_promise(*this) };
			}
			std::suspend_always initial_suspend()
			{
				return {};
			}
			auto final_suspend() noexcept
			{
				struct Awaiter
				{
					bool await_ready() const noexcept
					{
						return false;
					}
					std::coroutine_handle<> await_suspend(HandleType handle) const noexcept
					{
						auto& promise = handle.promise();
						if (promise.previous_)
						{
							return promise.previous_;
						}
						return std::noop_coroutine();
					}
					void await_resume() const noexcept
					{
					}
				};
				return Awaiter{};
			}
			void return_value(Result value)
			{
				result_.template emplace<ResultIndex>(std::move(value));
			}
			void unhandled_exception()
			{
				result_.template emplace<ExceptionIndex>(std::current_exception());
			}

			auto yield_value(auto&& effect)
			{
				using Effect = std::decay_t<decltype(effect)>;
				using EffectResultType = typename EffectTraits<Effect>::ResultType;
				constexpr auto index = FindFirstIndexOr<Effect, InvalidIndex, Effects...>;
				static_assert(index != InvalidIndex, "Yielded effect is not in the effect list");
				result_.template emplace<EffectsStartIndex + index>(
				    std::forward<decltype(effect)>(effect));
				struct Awaiter
				{
					bool await_ready() const noexcept
					{
						return false;
					}
					void await_suspend(HandleType handle) const noexcept
					{
					}
					EffectResultType await_resume() const noexcept
					{
						return std::move(std::get<EffectsResultsStartIndex + index>(self_.result_));
					}

					promise_type& self_;
				};
				return Awaiter{ *this };
			}

			std::coroutine_handle<> previous_;
			std::coroutine_handle<> inner_;
			std::array<std::size_t, sizeof...(Effects)> selfToInnerEffectIndexMapping_;
			std::array<std::size_t, sizeof...(Effects)> innerToSelfEffectIndexMapping_;
			std::pair<std::size_t, const void*> (*getPendingEffect_)(HandleType self) =
			    LeafGetPendingEffect;
			void (*resume_)(HandleType self, std::size_t payloadTypeIndex,
			                void* payload) = LeafResume;
			void (*cleanup_)(HandleType self) = nullptr;
			// 大小可能随类型参数改变的 result 字段放在最后，以保证之前的字段布局相同
			// 从而更可能通过 ICF 消除语义上重复的函数
			std::variant<std::monostate, Result, std::exception_ptr, Effects...,
			             typename EffectTraits<Effects>::ResultType...>
			    result_;

			static std::pair<std::size_t, const void*> LeafGetPendingEffect(HandleType self)
			{
				auto& promise = self.promise();
				assert(promise.inner_ == nullptr);
				const auto index = promise.result_.index();
				assert(index >= EffectsStartIndex && index < EffectsResultsStartIndex);
				return { index - EffectsStartIndex,
					     std::visit(
					         [](const auto& value) -> const void* { return std::addressof(value); },
					         promise.result_) };
			}

			static void LeafResume(HandleType self, std::size_t payloadTypeIndex, void* payload)
			{
				auto& promise = self.promise();
				assert(promise.inner_ == nullptr);
				DispatchIndices<sizeof...(Effects)>(
				    payloadTypeIndex,
				    [&]<std::size_t Index>(std::integral_constant<std::size_t, Index>) {
					    using EffectResultType =
					        std::variant_alternative_t<EffectsResultsStartIndex + Index,
					                                   decltype(promise.result_)>;
					    auto& effect = *static_cast<EffectResultType*>(payload);
					    promise.result_.template emplace<EffectsResultsStartIndex + Index>(
					        std::move(effect));
				    });
				self.resume();
			}
		};

		~EffectExecutor()
		{
			handle_.destroy();
		}

		EffectExecutor(const EffectExecutor&) = delete;
		EffectExecutor(EffectExecutor&&) = delete;
		EffectExecutor& operator=(const EffectExecutor&) = delete;
		EffectExecutor& operator=(EffectExecutor&&) = delete;

		template <typename EffectHandler>
		Result operator()(EffectHandler&& handler)
		{
			auto handle = handle_;
			// 第一次是 initial suspend
			handle.resume();
			while (true)
			{
				auto& promise = handle.promise();

				if (handle.done())
				{
					return std::move(std::get<ResultIndex>(promise.result_));
				}
				if (promise.result_.index() == ExceptionIndex)
				{
					std::rethrow_exception(std::get<ExceptionIndex>(promise.result_));
				}
				const auto visitor = [&](auto&& effect) {
					using EffectType = std::decay_t<decltype(effect)>;
					if constexpr (std::is_invocable_v<EffectHandler, EffectType>)
					{
						using EffectResultType = typename EffectTraits<EffectType>::ResultType;
						constexpr auto index =
						    FindFirstIndexOr<EffectType, InvalidIndex, Effects...>;
						static_assert(index != InvalidIndex, "Effect type mismatch in handler");
						auto effectResult = static_cast<EffectResultType>(
						    std::forward<EffectHandler>(handler)(std::move(effect)));
						promise.resume_(handle, index, &effectResult);
					}
					else
					{
						// 因为 result 的 variant 是平铺的存储，需要提供并非 Effect
						// 的处理，实际不应当执行到此处
						assert(!"No handler provided for the effect");
#if __cpp_lib_unreachable >= 202202L
						std::unreachable();
#else
						std::terminate();
#endif
					}
				};
				const auto [effectIndex, payload] = promise.getPendingEffect_(handle);
				DispatchIndices<sizeof...(Effects)>(
				    effectIndex,
				    [&]<std::size_t Index>(std::integral_constant<std::size_t, Index>) {
					    using EffectType = std::variant_alternative_t<EffectsStartIndex + Index,
					                                                  decltype(promise.result_)>;
					    assert(effectIndex == Index);
					    visitor(*static_cast<const EffectType*>(payload));
				    });
			}
		}

		// 递归调用时，使用 co_await 来传播 effect 到上层调用者，要求目标的 Effect 列表为当前
		// EffectExecutor 的 Effect 列表的子集，以保证上层调用者能够正确访问到 effect
		auto operator co_await() noexcept
		{
			return CoAwaiter{ handle_ };
		}

	private:
		static constexpr std::size_t ResultIndex = 1;
		static constexpr std::size_t ExceptionIndex = 2;
		static constexpr std::size_t EffectsStartIndex = 3;
		static constexpr std::size_t EffectsResultsStartIndex =
		    EffectsStartIndex + sizeof...(Effects);

		template <typename OtherResult, Effect... OtherEffects>
		friend class EffectExecutor;

		struct CoAwaiter
		{
			// 检查当前 EffectExecutor 的 Effect 列表是否与上层 EffectExecutor 的 Effect
			// 列表兼容，即当前 Effect 列表必须是上层 Effect 列表的子集
			template <typename PreviousEffectsSequence>
			static constexpr bool CheckIfCompatible()
			{
				using CurrentEffectsSequence = TypeSequence<Effects...>;
				constexpr auto mapping = GenerateTypeIndexMapping<InvalidIndex>(
				    CurrentEffectsSequence{}, PreviousEffectsSequence{});
				return std::find(mapping.begin(), mapping.end(), InvalidIndex) == mapping.end();
			}

			bool await_ready() const noexcept
			{
				return false;
			}

#if __cpp_deleted_function >= 202403L
			template <typename PreviousEffectExecutorPromise>
			HandleType await_suspend(
			    std::coroutine_handle<PreviousEffectExecutorPromise> handle) const noexcept =
			    delete ("Current Effect list must be a subset of the previous Effect list");
#endif

			template <typename PreviousEffectExecutorPromise>
			    requires(CheckIfCompatible<
			             typename PreviousEffectExecutorPromise::ExecutorType::EffectsSequence>())
			HandleType await_suspend(
			    std::coroutine_handle<PreviousEffectExecutorPromise> handle) const noexcept
			{
				using PreviousEffectExecutor = PreviousEffectExecutorPromise::ExecutorType;
				using PreviousResult = PreviousEffectExecutor::ResultType;
				using PreviousEffectsSequence = PreviousEffectExecutor::EffectsSequence;

				self_.promise().previous_ = handle;
				constexpr auto innerToSelfEffectIndexMapping =
				    GenerateTypeIndexMapping<InvalidIndex>(EffectsSequence{},
				                                           PreviousEffectsSequence{});
				// 不会触发，因为在 concepts 阶段就已经检查完毕
				static_assert(std::find(innerToSelfEffectIndexMapping.begin(),
				                        innerToSelfEffectIndexMapping.end(),
				                        InvalidIndex) == innerToSelfEffectIndexMapping.end(),
				              "Current Effect list must be a subset of the previous Effect list");
				self_.promise().innerToSelfEffectIndexMapping_ = innerToSelfEffectIndexMapping;
				handle.promise().inner_ = self_;
				handle.promise().selfToInnerEffectIndexMapping_ =
				    GenerateTypeIndexMapping<InvalidIndex>(PreviousEffectsSequence{},
				                                           TypeSequence<Effects...>{});

				handle.promise().getPendingEffect_ =
				    [](typename PreviousEffectExecutor::HandleType self)
				    -> std::pair<std::size_t, const void*> {
					auto& promise = self.promise();
					auto innerHandle = HandleType::from_address(promise.inner_.address());
					auto& innerPromise = innerHandle.promise();
					const auto [innerIndex, payload] = innerPromise.getPendingEffect_(innerHandle);
					assert(innerIndex >= 0 && innerIndex < sizeof...(Effects));
					const auto selfIndex = innerPromise.innerToSelfEffectIndexMapping_[innerIndex];
					assert(selfIndex != InvalidIndex);
					return { selfIndex, payload };
				};
				handle.promise().resume_ = [](typename PreviousEffectExecutor::HandleType self,
				                              std::size_t payloadTypeIndex, void* payload) {
					auto& promise = self.promise();
					auto innerHandle = HandleType::from_address(promise.inner_.address());
					auto& innerPromise = innerHandle.promise();
					const auto innerEffectIndex =
					    promise.selfToInnerEffectIndexMapping_[payloadTypeIndex];
					assert(innerEffectIndex != InvalidIndex &&
					       "Effect index mapping error in resume, handler returns wrong effect "
					       "result type?");
					innerPromise.resume_(innerHandle, innerEffectIndex, payload);
				};
				self_.promise().cleanup_ = [](HandleType self) {
					auto& promise = self.promise();
					auto previousHandle = PreviousEffectExecutor::HandleType::from_address(
					    promise.previous_.address());
					auto& previousPromise = previousHandle.promise();
					previousPromise.inner_ = nullptr;
					previousPromise.getPendingEffect_ = previousPromise.LeafGetPendingEffect;
					previousPromise.resume_ = previousPromise.LeafResume;
				};
				return self_;
			}
			Result await_resume() const
			{
				auto& promise = self_.promise();
				assert(promise.result_.index() == ResultIndex);
				promise.cleanup_(self_);
				return std::move(std::get<ResultIndex>(promise.result_));
			}

			HandleType self_;
		};

		HandleType handle_;

		EffectExecutor(HandleType handle) noexcept : handle_(handle)
		{
		}
	};
} // namespace AlgebraicEffect

#endif
