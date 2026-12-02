#include "BML/Result.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

namespace {

struct Diagnostic {
    std::string message;
};

struct DomainStatus {
    int detail = 0;
    std::string Message;

    explicit operator bool() const noexcept { return detail == 0; }
};

struct CopyOnly {
    explicit CopyOnly(int value) : value(value) {}

    CopyOnly(const CopyOnly &) = default;
    CopyOnly(CopyOnly &&) = delete;

    int value;
};

struct MoveOnly {
    explicit MoveOnly(int v) : value(std::make_unique<int>(v)) {}

    MoveOnly(MoveOnly &&) noexcept = default;
    MoveOnly &operator=(MoveOnly &&) noexcept = default;
    MoveOnly(const MoveOnly &) = delete;
    MoveOnly &operator=(const MoveOnly &) = delete;

    std::unique_ptr<int> value;
};

template <class T>
concept CanRvalueUnwrap = requires(T &&value) {
    std::move(value).Value();
};

template <class T>
concept CanConstRvalueUnwrap = requires(const T &&value) {
    std::move(value).Value();
};

template <class T>
concept CanConstRvalueDeref = requires(const T &&value) {
    *std::move(value);
};

template <class T>
concept CanValueOrFallback = requires(const T &r, int x) {
    r.ValueOr(x);
};

template <class T, class U>
concept CanRvalueValueOr = requires(T &&value, U &&fallback) {
    std::move(value).ValueOr(std::forward<U>(fallback));
};

template <class T, class U>
concept CanConstRvalueValueOr = requires(const T &&value, U &&fallback) {
    std::move(value).ValueOr(std::forward<U>(fallback));
};

static_assert(std::is_same_v<decltype(BML::Result<int>().GetStatus()), const BML::Error &>);
static_assert(std::is_same_v<decltype(BML::Result<int>().Error()), const BML::Error &>);
static_assert(!std::is_convertible_v<BML::Error, bool>);
static_assert(CanRvalueUnwrap<BML::Result<MoveOnly>>);
static_assert(!CanConstRvalueUnwrap<BML::Result<int>>);
static_assert(!CanConstRvalueDeref<BML::Result<int>>);
static_assert(!CanValueOrFallback<BML::Result<MoveOnly>>);
static_assert(CanRvalueValueOr<BML::Result<int>, int>);
static_assert(CanRvalueValueOr<BML::Result<MoveOnly>, MoveOnly>);
static_assert(!CanConstRvalueValueOr<BML::Result<int>, int>);
static_assert(!CanConstRvalueValueOr<BML::Result<MoveOnly>, MoveOnly>);

TEST(Result, DefaultStateIsFailureAndSynchronizesErrorStatus) {
    BML::Result<int> emptyInt;
    EXPECT_FALSE(emptyInt.Ok());
    EXPECT_FALSE(static_cast<bool>(emptyInt));
    EXPECT_FALSE(emptyInt.HasValue());
    EXPECT_EQ(emptyInt.Code(), BML_ERROR_FAIL);
    EXPECT_EQ(emptyInt.Error().Code, BML_ERROR_FAIL);
    EXPECT_TRUE(emptyInt.Error().IsFailure());
    EXPECT_FALSE(emptyInt.Error().Ok());
    EXPECT_NE(emptyInt.Error().Text(), "Success");
    EXPECT_STREQ(std::string(emptyInt.Error().Text()).c_str(), "Operation failed");

    BML::Result<void> emptyVoid;
    EXPECT_FALSE(emptyVoid.Ok());
    EXPECT_EQ(emptyVoid.Code(), BML_ERROR_FAIL);
    EXPECT_EQ(emptyVoid.Error().Code, BML_ERROR_FAIL);
    EXPECT_STREQ(std::string(emptyVoid.Error().Text()).c_str(), "Operation failed");
}

TEST(Result, PlainValueAndFailure) {
    auto success = BML::Result<int>::Success(42);
    ASSERT_TRUE(success);
    EXPECT_TRUE(success.Ok());
    EXPECT_TRUE(success.HasValue());
    EXPECT_EQ(success.Code(), BML_OK);
    EXPECT_EQ(success.Error().Code, BML_OK);
    EXPECT_TRUE(success.Error().Ok());
    EXPECT_EQ(success.Value(), 42);
    EXPECT_EQ(*success, 42);

    auto failure = BML::Result<int>::Failure(BML_ERROR_NOT_FOUND);
    EXPECT_FALSE(failure);
    EXPECT_FALSE(failure.HasValue());
    EXPECT_EQ(failure.Code(), BML_ERROR_NOT_FOUND);
    EXPECT_EQ(failure.Error().Code, BML_ERROR_NOT_FOUND);
    EXPECT_THROW((void)failure.Value(), BML::ResultError);
    EXPECT_THROW((void)*failure, BML::ResultError);
}

TEST(Result, ConflictingFailureDiagnosticCodeIsSynchronized) {
    auto conflict = BML::Result<int>::Failure(BML_ERROR_NOT_FOUND, {BML_ERROR_BUSY, "busy text"});
    EXPECT_EQ(conflict.Code(), BML_ERROR_NOT_FOUND);
    EXPECT_EQ(conflict.Error().Code, BML_ERROR_NOT_FOUND);
    EXPECT_EQ(conflict.Error().Text(), "busy text");

    auto positive = BML::Result<void>::Failure(BML_OK, {BML_ERROR_TIMEOUT, ""});
    EXPECT_EQ(positive.Code(), BML_ERROR_FAIL);
    EXPECT_EQ(positive.Error().Code, BML_ERROR_FAIL);
    EXPECT_STREQ(std::string(positive.Error().Text()).c_str(), "Operation failed");
}

TEST(Result, ResultErrorNormalizesNonNegativeCodesToFail) {
    const BML::ResultError fromDefaultError{BML::Error{}};
    EXPECT_EQ(fromDefaultError.Code(), BML_ERROR_FAIL);
    EXPECT_EQ(fromDefaultError.GetError().Code, BML_ERROR_FAIL);
    EXPECT_LT(fromDefaultError.Code(), BML_OK);

    const BML::ResultError fromOk(BML_OK, "unexpected ok");
    EXPECT_EQ(fromOk.Code(), BML_ERROR_FAIL);
    EXPECT_EQ(fromOk.GetError().Code, BML_ERROR_FAIL);

    const BML::ResultError fromNotFound(BML_ERROR_NOT_FOUND, "missing");
    EXPECT_EQ(fromNotFound.Code(), BML_ERROR_NOT_FOUND);
    EXPECT_EQ(fromNotFound.GetError().Text(), "missing");
}

TEST(Result, MoveOnlyRvalueUnwrapAndMoveConstructionConsumeCleanly) {
    auto produced = BML::Result<MoveOnly>::Success(MoveOnly(99));
    MoveOnly unwrapped = std::move(produced).Value();
    ASSERT_NE(unwrapped.value, nullptr);
    EXPECT_EQ(*unwrapped.value, 99);
    EXPECT_FALSE(produced.Ok());
    EXPECT_FALSE(produced.HasValue());
    EXPECT_EQ(produced.Code(), BML_OK);
    EXPECT_THROW((void)produced.Value(), BML::ResultError);
    try {
        (void)std::move(produced).Value();
        FAIL() << "Second consumption must throw ResultError";
    } catch (const BML::ResultError &error) {
        EXPECT_EQ(error.Code(), BML_ERROR_FAIL);
        EXPECT_NE(std::string(error.what()).find("already consumed"), std::string::npos);
    }

    auto src = BML::Result<MoveOnly, Diagnostic>::Success(MoveOnly(7), {"kept status"});
    BML::Result<MoveOnly, Diagnostic> moved(std::move(src));
    EXPECT_TRUE(moved.Ok());
    EXPECT_EQ(*moved->value, 7);
    EXPECT_FALSE(src.Ok());
    EXPECT_FALSE(src.HasValue());
    EXPECT_EQ(src.Code(), BML_OK);
    EXPECT_EQ(src.GetStatus().message, "kept status");
    EXPECT_THROW((void)src.Value(), BML::ResultError);

    auto dest = BML::Result<MoveOnly, Diagnostic>::Failure(BML_ERROR_BUSY);
    dest = std::move(moved);
    EXPECT_TRUE(dest.Ok());
    EXPECT_EQ(*(*std::move(dest)).value, 7);
    EXPECT_FALSE(moved.HasValue());

    auto fallback = BML::Result<MoveOnly>::Failure(BML_ERROR_NOT_FOUND)
                        .ValueOr(MoveOnly(123));
    EXPECT_EQ(*fallback.value, 123);
    EXPECT_EQ(BML::Result<int>::Success(10).ValueOr(5), 10);
    EXPECT_EQ(BML::Result<int>::Failure(BML_ERROR_FAIL).ValueOr(5), 5);
}

TEST(Result, DomainStatusSuccessUsesOperationCodeOnly) {
    DomainStatus failedLooking{1, "extra metadata"};
    auto ok = BML::Result<int, DomainStatus>::Success(12, failedLooking);
    EXPECT_TRUE(ok.Ok());
    EXPECT_EQ(ok.Code(), BML_OK);
    EXPECT_EQ(ok.Value(), 12);
    EXPECT_EQ(ok.GetStatus().detail, 1);

    DomainStatus okLooking{0, "domain message"};
    auto fail = BML::Result<int, DomainStatus>::Failure(BML_ERROR_BUSY, okLooking);
    EXPECT_FALSE(fail.Ok());
    EXPECT_EQ(fail.Code(), BML_ERROR_BUSY);
    EXPECT_EQ(fail.GetStatus().Message, "domain message");
    try {
        (void)fail.Value();
        FAIL() << "Expected ResultError";
    } catch (const BML::ResultError &error) {
        EXPECT_EQ(error.Code(), BML_ERROR_BUSY);
        EXPECT_NE(std::string(error.what()).find("domain message"), std::string::npos);
    }
}

TEST(Result, DiagnosticSurvivesValueConsumption) {
    using DetailedResult = BML::Result<std::unique_ptr<int>, Diagnostic>;
    auto result = DetailedResult::Success(std::make_unique<int>(42), {"retained"});

    ASSERT_TRUE(result);
    auto value = std::move(result).Value();
    ASSERT_NE(value, nullptr);
    EXPECT_EQ(*value, 42);
    EXPECT_FALSE(result);
    EXPECT_FALSE(result.HasValue());
    EXPECT_EQ(result.Code(), BML_OK);
    EXPECT_EQ(result.GetStatus().message, "retained");
    EXPECT_THROW((void)std::move(result).Value(), BML::ResultError);

    auto failure = DetailedResult::Failure(BML_ERROR_FAIL, {"failed"});
    EXPECT_EQ(failure.Code(), BML_ERROR_FAIL);
    EXPECT_EQ(failure.GetStatus().message, "failed");
}

TEST(Result, CopyOnlyValueCanBeConsumed) {
    auto result = BML::Result<CopyOnly>::Success(CopyOnly{42});
    ASSERT_TRUE(result);
    EXPECT_EQ(result.Value().value, 42);

    CopyOnly value = std::move(result).Value();
    EXPECT_EQ(value.value, 42);
    EXPECT_FALSE(result.HasValue());
    EXPECT_EQ(result.Code(), BML_OK);
}

TEST(Result, VoidUsesTheSameStatusRules) {
    auto success = BML::Result<void>::Success();
    EXPECT_TRUE(success);
    EXPECT_EQ(success.Code(), BML_OK);
    EXPECT_EQ(success.Error().Code, BML_OK);

    auto failure = BML::Result<void, Diagnostic>::Failure(BML_ERROR_INVALID_PARAMETER, {"invalid"});
    EXPECT_FALSE(failure);
    EXPECT_EQ(failure.Code(), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(failure.GetStatus().message, "invalid");
}

TEST(Result, FailureRequiresAnErrorCode) {
    auto value = BML::Result<int>::Failure(BML_OK);
    auto empty = BML::Result<void>::Failure(BML_OK);
    auto positive = BML::Result<void>::Failure(BML_OK + 1);

    EXPECT_FALSE(value);
    EXPECT_FALSE(empty);
    EXPECT_FALSE(positive);
    EXPECT_EQ(value.Code(), BML_ERROR_FAIL);
    EXPECT_EQ(empty.Code(), BML_ERROR_FAIL);
    EXPECT_EQ(positive.Code(), BML_ERROR_FAIL);
}

TEST(Result, FailedValueAccessPreservesTheExceptionFamilyAndExplainsTheError) {
    auto result =
        BML::Result<int, Diagnostic>::Failure(BML_ERROR_NOT_FOUND, {"Requested item is absent"});
    try {
        (void)result.Value();
        FAIL() << "A failed result must not produce a value";
    } catch (const BML::ResultError &error) {
        EXPECT_EQ(error.Code(), BML_ERROR_NOT_FOUND);
        const std::string message(error.what());
        EXPECT_NE(message.find("-3"), std::string::npos);
        EXPECT_NE(message.find("Requested item is absent"), std::string::npos);
    }
}

template <class, class = void>
struct HasTakeMember : std::false_type {};

template <class T>
struct HasTakeMember<T, std::void_t<decltype(std::declval<T>().Take())>> : std::true_type {};

static_assert(!HasTakeMember<BML::Result<int>>::value);
static_assert(!HasTakeMember<BML::Result<void>>::value);

TEST(Result, VoidValueUsesCheckedAccessContract) {
    auto success = BML::Result<void, Diagnostic>::Success({"operation finished"});
    ASSERT_TRUE(success);
    EXPECT_TRUE(success.HasValue());
    EXPECT_NO_THROW(success.Value());
    EXPECT_EQ(success.Code(), BML_OK);
    EXPECT_EQ(success.GetStatus().message, "operation finished");

    auto failure = BML::Result<void, Diagnostic>::Failure(BML_ERROR_BUSY, {"still in use"});
    EXPECT_FALSE(failure);
    EXPECT_FALSE(failure.HasValue());
    try {
        failure.Value();
        FAIL() << "A failed action must not be silently accepted";
    } catch (const BML::ResultError &error) {
        EXPECT_EQ(error.Code(), BML_ERROR_BUSY);
        const std::string message(error.what());
        EXPECT_NE(message.find(std::to_string(BML_ERROR_BUSY)), std::string::npos);
        EXPECT_NE(message.find("still in use"), std::string::npos);
    }
    EXPECT_EQ(failure.Code(), BML_ERROR_BUSY);
    EXPECT_EQ(failure.GetStatus().message, "still in use");
}

} // namespace
