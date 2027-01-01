// CRISP vs Qt synchronous event-dispatch microbenchmark (opt-in, local only).
//
// Build:
//   cmake -S . -B build -G "MinGW Makefiles" -DCRISP_BUILD_BENCHMARKS=ON
//   cmake --build build --target bench_event_vs_qt --parallel 2
// Run:
//   ./build/bench/bench_event_vs_qt.exe
//
// This tool is never registered with CTest and never asserts on elapsed time.
// CI gates stay deterministic (docs/quality/03, docs/quality/04); paired
// medians are printed for local comparison only. The only pass/fail check is
// the machine-independent invocation count: every timed dispatch must reach
// exactly the expected number of receivers on both sides.

#include <QCoreApplication>
#include <QEvent>
#include <QObject>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <vector>

#include "event/ct_dispatcher.h"
#include "event/ct_event.h"
#include "event/ct_event_set.h"
#include "event/ct_receiver.h"

namespace {

struct CtBenchPayload {
    int value = 0;
};

} // namespace

CRISP_EVENT_TYPE(CtBenchPayload, "BenchPayload");

namespace {

using namespace crisp::event;

using BenchSet = CtEventSet<CtBenchPayload>;
using BenchDispatcher = CtDispatcher<BenchSet>;

/// Qt receiver that counts delivered QEvent::User events (no moc needed).
class CtQtSink : public QObject {
public:
    int calls = 0;

    bool event(QEvent* event) override {
        if (event->type() == QEvent::User) {
            ++calls;
            event->accept();
            return true;
        }
        return QObject::event(event);
    }
};

/// Run `body` for `iterations` iterations and return nanoseconds per call.
template <typename Fn>
double measureNsPerOp(int iterations, Fn&& body) {
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < iterations; ++i)
        body();
    const auto end = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::nano>(end - start).count() /
           static_cast<double>(iterations);
}

double medianOf(std::vector<double> samples) {
    std::sort(samples.begin(), samples.end());
    return samples[samples.size() / 2];
}

void printResult(const char* name, const std::vector<double>& crisp,
                 const std::vector<double>& qt) {
    const double crispNs = medianOf(crisp);
    const double qtNs = medianOf(qt);
    const double ratio = qtNs > 0.0 ? crispNs / qtNs : 0.0;
    std::printf("[bench] %-28s crisp=%8.1f ns/op  qt=%8.1f ns/op  "
                "crisp/qt=%.2fx\n",
                name, crispNs, qtNs, ratio);
}

/// CRISP send (one handler) vs QCoreApplication::sendEvent (one QObject).
bool runSendCase(int rounds, int iterations) {
    auto dispatcher = std::make_shared<BenchDispatcher>();
    auto receiver = createReceiver<CtReceiver>();
    int crispCalls = 0;
    auto token = dispatcher->addHandler<CtBenchPayload>(
        receiver, [&](CtEvent<CtBenchPayload>& ev) {
            ++crispCalls;
            ev.accept();
        });

    CtQtSink sink;
    QEvent qtEvent(QEvent::User);
    CtEvent<CtBenchPayload> ev(CtBenchPayload{1});
    std::vector<double> crispSamples;
    std::vector<double> qtSamples;

    for (int r = 0; r < rounds; ++r) {
        crispSamples.push_back(measureNsPerOp(iterations, [&] {
            dispatcher->send(receiver, ev);
        }));
        qtSamples.push_back(measureNsPerOp(iterations, [&] {
            QCoreApplication::sendEvent(&sink, &qtEvent);
        }));
    }
    printResult("send (1 receiver)", crispSamples, qtSamples);

    const int expected = rounds * iterations;
    const bool ok = crispCalls == expected && sink.calls == expected;
    if (!ok) {
        std::printf("[bench] ERROR: call counts crisp=%d qt=%d expected=%d\n",
                    crispCalls, sink.calls, expected);
    }
    (void)token;
    return ok;
}

/// CRISP broadcast to N receivers vs Qt sendEvent to N QObjects.
bool runBroadcastCase(int rounds, int iterations, int receiverCount) {
    auto dispatcher = std::make_shared<BenchDispatcher>();
    std::vector<std::shared_ptr<CtReceiver>> receivers;
    std::vector<CtHandlerToken> tokens;
    int crispCalls = 0;
    for (int i = 0; i < receiverCount; ++i) {
        receivers.push_back(createReceiver<CtReceiver>());
        tokens.push_back(dispatcher->addHandler<CtBenchPayload>(
            receivers.back(),
            [&](CtEvent<CtBenchPayload>&) { ++crispCalls; }));
    }

    std::vector<std::unique_ptr<CtQtSink>> sinks;
    for (int i = 0; i < receiverCount; ++i)
        sinks.push_back(std::make_unique<CtQtSink>());

    QEvent qtEvent(QEvent::User);
    CtEvent<CtBenchPayload> ev(CtBenchPayload{1});
    std::vector<double> crispSamples;
    std::vector<double> qtSamples;

    for (int r = 0; r < rounds; ++r) {
        crispSamples.push_back(measureNsPerOp(iterations, [&] {
            dispatcher->broadcast(ev);
        }));
        qtSamples.push_back(measureNsPerOp(iterations, [&] {
            for (auto& sink : sinks)
                QCoreApplication::sendEvent(sink.get(), &qtEvent);
        }));
    }
    printResult("broadcast (4 receivers)", crispSamples, qtSamples);

    int qtCalls = 0;
    for (const auto& sink : sinks)
        qtCalls += sink->calls;
    const int expected = rounds * iterations * receiverCount;
    const bool ok = crispCalls == expected && qtCalls == expected;
    if (!ok) {
        std::printf("[bench] ERROR: call counts crisp=%d qt=%d expected=%d\n",
                    crispCalls, qtCalls, expected);
    }
    return ok;
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    (void)app;

    constexpr int kRounds = 15;
    constexpr int kIterations = 20000;
    std::printf("[bench] CRISP vs Qt sync event dispatch (informational only; "
                "not a CI gate)\n");

    bool ok = runSendCase(kRounds, kIterations);
    ok = runBroadcastCase(kRounds, kIterations, 4) && ok;
    std::printf("[bench] deterministic invocation-count check: %s\n",
                ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
