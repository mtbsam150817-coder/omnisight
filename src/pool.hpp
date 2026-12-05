// OMNISIGHT v2 — fixed thread pool. Workers get an 8 MB stack (std::regex is recursive).
#pragma once
#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <vector>

class Pool {
public:
    explicit Pool(int n) {
        n = n < 1 ? 1 : n;
        for (int i = 0; i < n; i++) {
            HANDLE h = CreateThread(nullptr, 8 << 20, &Pool::entry, this, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
            if (h) threads_.push_back(h);
        }
    }
    ~Pool() {
        {
            std::lock_guard<std::mutex> g(mx_);
            stop_ = true;
        }
        cv_.notify_all();
        for (HANDLE h : threads_) {
            WaitForSingleObject(h, INFINITE);
            CloseHandle(h);
        }
    }
    void submit(std::function<void()> f) {
        {
            std::lock_guard<std::mutex> g(mx_);
            q_.push_back(std::move(f));
            pending_++;
        }
        cv_.notify_one();
    }
    // Wait for everything submitted so far. `tick` runs every ~100 ms while waiting.
    void wait(const std::function<void()>& tick = nullptr) {
        std::unique_lock<std::mutex> lk(mx_);
        while (pending_ > 0) {
            done_cv_.wait_for(lk, std::chrono::milliseconds(100));
            if (tick) {
                lk.unlock();
                tick();
                lk.lock();
            }
        }
    }
    void clear_queue() {   // drop jobs that have not started (cancel)
        std::lock_guard<std::mutex> g(mx_);
        pending_ -= (int)q_.size();
        q_.clear();
        done_cv_.notify_all();
    }

private:
    static DWORD WINAPI entry(LPVOID p) {
        static_cast<Pool*>(p)->loop();
        return 0;
    }
    void loop() {
        for (;;) {
            std::function<void()> f;
            {
                std::unique_lock<std::mutex> lk(mx_);
                cv_.wait(lk, [&] { return stop_ || !q_.empty(); });
                if (q_.empty()) return;
                f = std::move(q_.front());
                q_.pop_front();
            }
            try {
                f();
            } catch (...) {
            }
            {
                std::lock_guard<std::mutex> g(mx_);
                pending_--;
            }
            done_cv_.notify_all();
        }
    }
    std::vector<HANDLE> threads_;
    std::deque<std::function<void()>> q_;
    std::mutex mx_;
    std::condition_variable cv_, done_cv_;
    int pending_ = 0;
    bool stop_ = false;
};

// Run fn(i) for i in [0,n) on a temporary pool.
inline void parallel_for(int n, int threads, const std::function<void(int)>& fn) {
    if (n <= 0) return;
    Pool p(threads < n ? threads : n);
    for (int i = 0; i < n; i++) p.submit([i, &fn] { fn(i); });
    p.wait();
}
