#include "TestTime.h"

#include <algorithm>
#include <atomic>

namespace leolink::TestTime {

namespace {
// Thousandths, so it can be atomic: the Baichuan clients read it from their
// own threads.
std::atomic<int> g_permille{1000};
}

void setScale(double factor)
{
    g_permille.store(std::max(1, int(factor * 1000.0 + 0.5)));
}

int scaled(int ms)
{
    const int permille = g_permille.load();
    if (permille == 1000)
        return ms;
    return std::max(1, int((long long)ms * permille / 1000));
}

} // namespace leolink::TestTime
