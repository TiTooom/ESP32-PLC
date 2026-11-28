#include <plc/connection_budget.h>

namespace plc {

ConnectionPlan planConnections(const ConnectionRequest& request)
{
    ConnectionPlan plan;
    if (request.totalSockets > request.reservedSockets) {
        plan.available = static_cast<uint16_t>(request.totalSockets - request.reservedSockets);
    }
    plan.requested = request.webSockets;
    if (request.webSockets == 0) return plan;

    const bool listed = request.serviceCount <= kMaxNetworkServices;
    const size_t count = listed ? request.serviceCount : 0;
    for (size_t i = 0; i < count; ++i) {
        plan.requested = static_cast<uint16_t>(plan.requested + request.serviceSockets[i]);
    }
    if (request.webSockets > plan.available) {
        if (listed) plan.status = BudgetStatus::kNoRoomForWeb;
        return plan;
    }
    plan.webServed = true;
    plan.used = request.webSockets;
    if (!listed) return plan;

    plan.status = BudgetStatus::kFits;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t sockets = request.serviceSockets[i];
        if (sockets == 0) continue;
        if (sockets <= plan.available - plan.used) {
            plan.served[i] = true;
            plan.used = static_cast<uint16_t>(plan.used + sockets);
        } else if (plan.status == BudgetStatus::kFits) {
            plan.status = BudgetStatus::kOverBudget;
            plan.firstRefused = static_cast<uint8_t>(i);
        }
    }
    return plan;
}

}  // namespace plc
