#include "models.h"

std::vector<TimeSlot> build_time_grid(int days, int periods) {
    std::vector<TimeSlot> grid;
    grid.reserve(static_cast<std::size_t>(days) * static_cast<std::size_t>(periods));
    for (int d = 1; d <= days; ++d) {
        for (int p = 1; p <= periods; ++p) {
            grid.emplace_back(d, p);
        }
    }
    return grid;
}
