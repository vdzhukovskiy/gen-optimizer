#pragma once
#include <QString>
#include <functional>
#include <stop_token>

namespace coverage
{
struct Request
{
   QString input, layer, key, profile, directory;
   QString check_file, check_layer;
};
enum class Status
{
   Success = 0,
   InvalidInput = 2,
   NoMatch = 3,
   Error = 4,
   Cancelled = 5
};
struct Result
{
   Status status;
   QString message;
};
using Progress = std::function<void(int, int)>;
Result run(const Request &request, std::stop_token stop = {}, const Progress &progress = {});
} // namespace coverage
