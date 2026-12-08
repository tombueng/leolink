// Waits that tests may shorten.
#pragma once

namespace leolink {

/// leolink's protocol and recovery waits are seconds long on purpose — a
/// camera's reply timeout, a detector's pause before it tries again, the
/// time before a subscription is renewed. A test that checks what happens
/// when one runs out used to wait it out in full: ten seconds at a time, a
/// minute or more of the suite. Those waits are passed through scaled(), and
/// a test can shrink them all at once. Outside tests the scale is 1 and
/// nothing changes.
namespace TestTime {

/// Multiplies every scaled wait by `factor` (0.05 makes 10 s into 0.5 s).
/// Tests only; 1 puts it back.
void setScale(double factor);

/// `ms`, scaled; never below 1 ms. Safe from any thread.
int scaled(int ms);

} // namespace TestTime
} // namespace leolink
