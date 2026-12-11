#pragma once

#include "domain/model.h"
#include <stdexcept>
#include <variant>

namespace smartschedule {

struct ConstraintIssue {
    std::string constraintCode, type, message;
    std::vector<EntityId> courseIds, entryIds, resourceIds;
    std::vector<std::int64_t> proposedIndices;
    std::vector<int> overlappingWeeks;
    std::optional<TimeSlot> overlap;
};
struct ValidationReport {
    std::vector<ConstraintIssue> issues;
    bool ok() const noexcept { return issues.empty(); }
};
enum class ErrorCode {
    NotConfigured, InvalidInput, NotFound, DuplicateCode, ValidationFailed,
    StaleContext, NotExecutable, Busy, StorageError, InternalError
};
struct ServiceError {
    ErrorCode code;
    std::string userMessage;
    std::optional<ValidationReport> validation;
    std::string diagnosticId;
};
struct Unit {};

template <class T>
class Result {
public:
    static Result success(T value) { return Result(std::move(value)); }
    static Result failure(ServiceError error) { return Result(std::move(error)); }
    bool hasValue() const noexcept { return std::holds_alternative<T>(data_); }
    const T& value() const { return std::get<T>(data_); }
    T& value() { return std::get<T>(data_); }
    const ServiceError& error() const { return std::get<ServiceError>(data_); }
private:
    explicit Result(T value) : data_(std::move(value)) {}
    explicit Result(ServiceError error) : data_(std::move(error)) {}
    std::variant<T, ServiceError> data_;
};

}  // namespace smartschedule
