#include <afterhours/src/plugins/native_dialogs.h>
#include <cassert>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

int main() {
    using namespace afterhours::native_dialogs;

    std::optional<std::pair<Request, Completion>> captured;
    bool cancel_called = false;
    Queue queue(AsyncBackend{[&](const Request &req, Completion done) {
        captured.emplace(req, std::move(done));
        return CancelFn{[&] { cancel_called = true; }};
    }});

    auto id = queue.submit({.kind = Kind::OpenFile, .title = "Pick"});
    queue.process_pending();
    assert(captured && captured->first.title == "Pick");
    assert(!queue.take_result(id));

    captured->second(Selected{std::filesystem::path("/tmp/chosen.txt")});
    assert(!queue.take_result(id));
    queue.process_pending();
    auto result = queue.take_result(id);
    assert(result && std::holds_alternative<Selected>(*result));
    assert(std::get<Selected>(*result).path == "/tmp/chosen.txt");

    auto id2 = queue.submit({});
    queue.process_pending();
    captured->second(Cancelled{});
    queue.poll();
    assert(std::holds_alternative<Cancelled>(*queue.take_result(id2)));

    captured.reset();
    auto id3 = queue.submit({});
    assert(queue.cancel(id3));
    queue.process_pending();
    assert(!captured);
    assert(std::holds_alternative<Cancelled>(*queue.take_result(id3)));

    auto id4 = queue.submit({});
    queue.process_pending();
    assert(captured);
    auto late = captured->second;
    assert(queue.cancel(id4));
    assert(cancel_called);
    queue.process_pending();
    assert(std::holds_alternative<Cancelled>(*queue.take_result(id4)));
    late(Selected{std::filesystem::path("/tmp/late.txt")});
    queue.process_pending();
    assert(!queue.take_result(id4));
    assert(!queue.cancel(9999));

    // Completion retires the cancel entry: cancelling a finished request
    // cannot claim success or fire the backend's cancel late, a synchronous
    // completion (the Unsupported/Error paths) behaves the same, and a
    // backend that completes twice cannot resurrect a taken result.
    {
        std::vector<Completion> done;
        int cancels = 0;
        Queue q(AsyncBackend{[&](const Request &, Completion completion) {
            done.push_back(std::move(completion));
            return CancelFn{[&] { ++cancels; }};
        }});
        auto done_id = q.submit({});
        q.process_pending();
        done[0](Cancelled{});
        q.poll();
        assert(q.take_result(done_id));
        assert(!q.cancel(done_id));
        assert(cancels == 0);
        done[0](Selected{std::filesystem::path("/tmp/again.txt")});
        q.poll();
        assert(!q.take_result(done_id));
    }
    {
        int cancels = 0;
        Queue q(AsyncBackend{[&](const Request &, Completion completion) {
            completion(Unsupported{});
            return CancelFn{[&] { ++cancels; }};
        }});
        auto sync_id = q.submit({});
        q.process_pending();
        assert(std::holds_alternative<Unsupported>(*q.take_result(sync_id)));
        assert(!q.cancel(sync_id));
        assert(cancels == 0);
    }
    {
        Queue q(AsyncBackend{
            [](const Request &, Completion completion) -> CancelFn {
                completion(Selected{std::filesystem::path("/tmp/done.txt")});
                throw std::runtime_error("after completion");
            }});
        auto id = q.submit({});
        q.process_pending();
        assert(std::holds_alternative<Selected>(*q.take_result(id)));
        assert(!q.cancel(id));
    }
    // A dialog can outlive its queue; the late completion must land in
    // state the completion itself keeps alive, not in a freed Queue.
    {
        Completion late;
        {
            Queue q(AsyncBackend{[&](const Request &, Completion completion) {
                late = std::move(completion);
                return CancelFn{};
            }});
            q.submit({});
            q.process_pending();
        }
        late(Selected{std::filesystem::path("/tmp/after.txt")});
    }

#ifndef __APPLE__
    Queue native(native_async_backend());
    auto nid = native.submit({});
    native.process_pending();
    assert(std::holds_alternative<Unsupported>(*native.take_result(nid)));
#endif
    return 0;
}
