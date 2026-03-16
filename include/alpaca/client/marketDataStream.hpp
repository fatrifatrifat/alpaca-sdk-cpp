#pragma once
#include <alpaca/client/environment.hpp>
#include <alpaca/client/websocketClient.hpp>
#include <alpaca/models/streaming/marketdata.hpp>
#include <atomic>
#include <format>
#include <glaze/glaze.hpp>
#include <string>
#include <vector>

namespace alpaca {

template <class Env = Environment, class Ws = WebSocketClient>
class MarketDataStreamT {
public:
  explicit MarketDataStreamT(const Env &env, Ws ws = Ws{})
      : env_(env), ws_(std::move(ws)) {}

  void Connect(MarketDataSubscription sub, MarketDataCallbacks cbs) {
    sub_ = std::move(sub);
    cbs_ = std::move(cbs);
    state_ = State::Connecting;

    std::string url = env_.GetStreamDataUrl(sub_.feed);

    WsCallbacks wsCbs;
    wsCbs.onMessage = [this](const std::string &raw) { OnMessage(raw); };
    wsCbs.onClose = [this]() {
      state_ = State::Disconnected;
      if (cbs_.onDisconnected)
        cbs_.onDisconnected();
    };
    wsCbs.onError = [this](const std::string &reason) {
      if (cbs_.onError)
        cbs_.onError(APIError{ErrorCode::Connection, reason});
    };
    ws_.Connect(url, std::move(wsCbs));
  }

  void Disconnect() { ws_.Disconnect(); }

  bool IsConnected() const { return ws_.IsConnected(); }

private:
  enum class State { Disconnected, Connecting, Authenticated, Subscribed };

  void OnMessage(const std::string &raw) {
    std::vector<glz::generic> msgs;
    auto err = glz::read_json(msgs, raw);
    if (err) {
      if (cbs_.onError)
        cbs_.onError(
            APIError{ErrorCode::JSONParsing, glz::format_error(err, raw)});
      return;
    }

    for (auto &elem : msgs) {
      const auto *pobj = elem.get_if<glz::generic::object_t>();
      if (!pobj)
        continue;
      const auto &obj = *pobj;

      auto str = [&](std::string_view key) -> std::string {
        auto it = obj.find(key);
        if (it == obj.end())
          return {};
        const auto *s = it->second.get_if<std::string>();
        return s ? *s : "";
      };
      auto dbl = [&](std::string_view key) -> double {
        auto it = obj.find(key);
        if (it == obj.end())
          return 0.0;
        const auto *d = it->second.get_if<double>();
        return d ? *d : 0.0;
      };
      auto i64 = [&](std::string_view key) -> int64_t {
        return static_cast<int64_t>(dbl(key));
      };

      const std::string T = str("T");

      if (T == "success") {
        const std::string msg = str("msg");
        if (msg == "connected") {
          SendAuth();
        } else if (msg == "authenticated") {
          state_ = State::Authenticated;
          if (cbs_.onConnected)
            cbs_.onConnected();
          SendSubscribe();
        }
      } else if (T == "subscription") {
        state_ = State::Subscribed;
      } else if (T == "error") {
        if (cbs_.onError)
          cbs_.onError(APIError{ErrorCode::Connection, str("msg"),
                                static_cast<int>(dbl("code"))});
      } else if (T == "t") {
        if (cbs_.onTrade) {
          StreamTrade t;
          t.symbol = str("S");
          t.timestamp = str("t");
          t.exchange = str("x");
          t.tape = str("z");
          t.price = dbl("p");
          t.size = i64("s");
          cbs_.onTrade(std::move(t));
        }
      } else if (T == "q") {
        if (cbs_.onQuote) {
          StreamQuote q;
          q.symbol = str("S");
          q.timestamp = str("t");
          q.askPrice = dbl("ap");
          q.bidPrice = dbl("bp");
          q.askSize = i64("as");
          q.bidSize = i64("bs");
          cbs_.onQuote(std::move(q));
        }
      } else if (T == "b") {
        if (cbs_.onBar) {
          StreamBar b;
          b.symbol = str("S");
          b.timestamp = str("t");
          b.open = dbl("o");
          b.high = dbl("h");
          b.low = dbl("l");
          b.close = dbl("c");
          b.vwap = dbl("vw");
          b.volume = i64("v");
          b.numTrades = i64("n");
          cbs_.onBar(std::move(b));
        }
      }
      // Unknown T values are silently ignored
    }
  }

  void SendAuth() {
    ws_.Send(std::format(R"({{"action":"auth","key":"{}","secret":"{}"}})",
                         env_.GetID(), env_.GetSecret()));
  }

  void SendSubscribe() {
    ws_.Send(std::format(
        R"({{"action":"subscribe","trades":{},"quotes":{},"bars":{}}})",
        FormatList(sub_.trades), FormatList(sub_.quotes),
        FormatList(sub_.bars)));
  }

  static std::string FormatList(const std::vector<std::string> &syms) {
    std::string result = "[";
    for (std::size_t i = 0; i < syms.size(); ++i) {
      result += '"';
      result += syms[i];
      result += '"';
      if (i + 1 < syms.size())
        result += ',';
    }
    result += ']';
    return result;
  }

  Env env_;
  Ws ws_;
  MarketDataSubscription sub_;
  MarketDataCallbacks cbs_;
  std::atomic<State> state_{State::Disconnected};
};

using MarketDataStream = MarketDataStreamT<Environment, WebSocketClient>;

} // namespace alpaca
