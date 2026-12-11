#pragma once

#include "domain/model.h"

namespace smartschedule {

// Read-only fixture for checking the common model and desktop render pipeline.
// This class deliberately does not represent catalog CRUD or database loading.
class BaselinePreviewService {
public:
    ScheduleContext exampleContext() const;
};

}  // namespace smartschedule
