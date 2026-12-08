#pragma once

#include <common/error.hpp>
#include <db/repository.hpp>
#include <db/sqlite_conn.hpp>

#include <boost/asio/async_result.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/dispatch.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/thread_pool.hpp>
#include <boost/asio/use_awaitable.hpp>

#include <future>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

namespace rsscat::db {

/// Serialized async SQLite database service.
/// Runs all SQLite queries on a dedicated single worker thread so network I/O coroutines never
/// block on disk and writes are naturally serialized without SQLITE_BUSY contention.
class Database {
 public:
  ~Database();

  Database(const Database&) = delete;
  Database& operator=(const Database&) = delete;

  [[nodiscard]] static Result<std::shared_ptr<Database>> open(const std::string& path);

  /// Synchronous execution (for startup/shutdown and unit tests).
  template <class Fn>
  auto sync(Fn&& fn) -> std::invoke_result_t<Fn, Repository&> {
    using Ret = std::invoke_result_t<Fn, Repository&>;
    std::promise<Ret> prom;
    auto fut = prom.get_future();
    boost::asio::post(pool_, [this, fn = std::forward<Fn>(fn), prom = std::move(prom)]() mutable {
      try {
        Repository repo(conn_);
        if constexpr (std::is_void_v<Ret>) {
          fn(repo);
          prom.set_value();
        } else {
          prom.set_value(fn(repo));
        }
      } catch (...) {
        prom.set_exception(std::current_exception());
      }
    });
    return fut.get();
  }

  /// Asynchronous coroutine execution: hops to DB thread, executes `fn(Repository&)`, resumes on
  /// caller's executor.
  template <class Fn>
  auto exec(Fn&& fn) -> boost::asio::awaitable<std::invoke_result_t<Fn, Repository&>> {
    using Ret = std::invoke_result_t<Fn, Repository&>;
    auto caller_ex = co_await boost::asio::this_coro::executor;
    co_return co_await boost::asio::async_initiate<decltype(boost::asio::use_awaitable),
                                                   void(Ret)>(
        [this, caller_ex](auto handler, auto work) mutable {
          boost::asio::post(
              pool_, [this, caller_ex, handler = std::move(handler),
                      work = std::move(work)]() mutable {
                Repository repo(conn_);
                Ret res = work(repo);
                boost::asio::post(caller_ex,
                                  [handler = std::move(handler), res = std::move(res)]() mutable {
                                    std::move(handler)(std::move(res));
                                  });
              });
        },
        boost::asio::use_awaitable, std::forward<Fn>(fn));
  }

  void shutdown();

 private:
  explicit Database(SqliteConn conn);

  SqliteConn conn_;
  boost::asio::thread_pool pool_{1};
  bool stopped_ = false;
};

}  // namespace rsscat::db
