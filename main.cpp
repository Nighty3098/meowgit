#include <iostream>
#include <cpr/cpr.h>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <vector>
#include <algorithm>

#if defined(_WIN32)

#elif defined(__unix__) || defined(__APPLE__)
#include <sys/ioctl.h>
#include <unistd.h>
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

using json = nlohmann::json;

static const char *QUERY = R"(
query($login: String!, $cursor: String) {
  user(login: $login) {
    login
    followers { totalCount }
    following { totalCount }
    repositories(first: 100, after: $cursor, ownerAffiliations: OWNER,
                 orderBy: {field: NAME, direction: ASC}) {
      totalCount
      pageInfo { hasNextPage endCursor }
      nodes {
        name url stargazerCount forkCount
        openIssues: issues(states: OPEN)     { totalCount }
        closedIssues: issues(states: CLOSED) { totalCount }
        issues(first: 100, orderBy: {field: CREATED_AT, direction: DESC}) {
          totalCount nodes { title url state }
        }
        forks(first: 100) { totalCount nodes { nameWithOwner url } }
        pullRequests(first: 100, orderBy: {field: CREATED_AT, direction: DESC}) {
          totalCount nodes { title url state }
        } 
      }
    }
  }
})";

int get_terminal_width()
{
#if defined(_WIN32)
  CONSOLE_SCREEN_BUFFER_INFO csbi;
  if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi))
  {
    return csbi.srWindow.Right - csbi.srWindow.Left + 1;
  }
#elif defined(__unix__) || defined(__APPLE__)
  struct winsize w;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &w) == 0 && w.ws_col > 0)
  {
    return w.ws_col;
  }
#endif
  return 80;
}

nlohmann::json get_github_json(const std::string &username, const std::string &token)
{
  json result, cursor = nullptr;

  do
  {
    json body = {{"query", QUERY}, {"variables", {{"login", username}, {"cursor", cursor}}}};
    auto r = cpr::Post(cpr::Url{"https://api.github.com/graphql"},
                       cpr::Header{{"Authorization", "Bearer " + token}, {"User-Agent", "meowgit"}},
                       cpr::Body{body.dump()});

    if (r.status_code != 200)
      return {};
    json page = json::parse(r.text);
    if (page.contains("errors"))
      return {};

    if (result.empty())
      result = page;
    else
    {
      auto &nodes = result["data"]["user"]["repositories"]["nodes"];
      for (auto &n : page["data"]["user"]["repositories"]["nodes"])
        nodes.push_back(n);
    }

    cursor = page["data"]["user"]["repositories"]["pageInfo"]["endCursor"];
  } while (cursor != nullptr);

  return result;
}

bool save_cache(const std::filesystem::path &cache_path, nlohmann::json &github_json)
{
  std::ofstream file(cache_path);
  if (!file.is_open())
  {
    return false;
  }
  file << github_json;
  file.flush();

  if (!file)
  {
    return false;
  }

  return true;
}

void get_json(const std::filesystem::path &cache_path, nlohmann::json &github_json, const std::string &username, const std::string &token)
{
  if (std::filesystem::exists(cache_path))
  {
    auto age = std::filesystem::file_time_type::clock::now() - std::filesystem::last_write_time(cache_path);
    if (age > std::chrono::hours(3))
    {
      github_json = get_github_json(username, token);
      if (!save_cache(cache_path, github_json))
      {
        std::cerr << "Error caching" << std::endl;
      }
    }
    else
    {
      std::ifstream file(cache_path);
      if (!file.is_open())
      {
        github_json = get_github_json(username, token);
        if (!save_cache(cache_path, github_json))
        {
          std::cerr << "Error caching" << std::endl;
        }
      }
      else
      {
        std::string cache((std::istreambuf_iterator<char>(file)),
                          std::istreambuf_iterator<char>());
        github_json = nlohmann::json::parse(cache);
      }
    }
  }
  else
  {
    github_json = get_github_json(username, token);
    if (!save_cache(cache_path, github_json))
    {
      std::cerr << "Error caching" << std::endl;
    }
  }
}
nlohmann::json parse_github_json(const nlohmann::json &github_json)
{
  using json = nlohmann::json;
  const auto &user = github_json.at("data").at("user");
  const auto &repos = user.at("repositories");

  long long stars = 0, forks = 0, openIssues = 0, closedIssues = 0;
  json reposOut = json::array();

  for (const auto &r : repos.value("nodes", json::array()))
  {
    stars += r.value("stargazerCount", 0LL);
    forks += r.value("forkCount", 0LL);
    if (r.contains("openIssues"))
      openIssues += r["openIssues"].value("totalCount", 0LL);
    if (r.contains("closedIssues"))
      closedIssues += r["closedIssues"].value("totalCount", 0LL);

    auto items = [&](const char *key, const char *field)
    {
      json arr = json::array();
      for (const auto &n : r.value(key, json::object()).value("nodes", json::array()))
      {
        json item = {{"title", n.value(field, "")}, {"url", n.value("url", "")}};
        if (n.contains("state"))
          item["state"] = n.value("state", "");
        arr.push_back(item);
      }
      return arr;
    };

    reposOut.push_back({{"name", r.value("name", "")},
                        {"url", r.value("url", "")},
                        {"stars", r.value("stargazerCount", 0LL)},
                        {"forksCount", r.value("forkCount", 0LL)},
                        {"issuesCount", r.value("openIssues", json::object()).value("totalCount", 0LL)},
                        {"issues", items("issues", "title")},
                        {"forks", items("forks", "nameWithOwner")},
                        {"pullRequests", items("pullRequests", "title")}});
  }

  return {
      {"followers", user.at("followers").at("totalCount").get<long long>()},
      {"following", user.at("following").at("totalCount").get<long long>()},
      {"repoCount", repos.at("totalCount").get<long long>()},
      {"stars", stars},
      {"forks", forks},
      {"openIssues", openIssues},
      {"closedIssues", closedIssues},
      {"repos", std::move(reposOut)}};
}

void print_dashboard(const nlohmann::json &parsed_json, const std::string &username)
{
  const std::string reset = "\033[0m";

  const std::string bold = "\033[1m";
  const std::string dim = "\033[2m";
  const std::string italic = "\033[3m";
  const std::string underline = "\033[4m";
  const std::string blink = "\033[5m";
  const std::string inverse = "\033[7m";
  const std::string hidden = "\033[8m";
  const std::string strikethrough = "\033[9m";

  const std::string fg_black = "\033[30m";
  const std::string fg_red = "\033[31m";
  const std::string fg_green = "\033[32m";
  const std::string fg_yellow = "\033[33m";
  const std::string fg_blue = "\033[34m";
  const std::string fg_magenta = "\033[35m";
  const std::string fg_cyan = "\033[36m";
  const std::string fg_white = "\033[37m";

  const std::string fg_bright_black = "\033[90m";
  const std::string fg_bright_red = "\033[91m";
  const std::string fg_bright_green = "\033[92m";
  const std::string fg_bright_yellow = "\033[93m";
  const std::string fg_bright_blue = "\033[94m";
  const std::string fg_bright_magenta = "\033[95m";
  const std::string fg_bright_cyan = "\033[96m";
  const std::string fg_bright_white = "\033[97m";

  auto repeat = [](const std::string &s, std::size_t n)
  {
    std::string out;
    for (int i = 0; i < n; ++i)
      out += s;
    return out;
  };

  int left_w = (std::max)((int)username.size() + 2, 24);
  for (auto &p : parsed_json["repos"])
    left_w = (std::max)(left_w, (int)p["name"].get<std::string>().size() + 2);

  auto pad = [&](const std::string &s, int width)
  {
    int sp = width - (int)s.size();
    return s + repeat(" ", sp > 0 ? sp : 0);
  };

  std::vector<std::string> left_column;
  left_column.push_back(repeat(" ", left_w));
  left_column.push_back(pad(" " + username, left_w));
  left_column.push_back(repeat(" ", left_w));
  left_column.push_back(pad(" Stars: " + std::to_string(parsed_json["stars"].get<long long>()), left_w));
  left_column.push_back(pad(" Followers: " + std::to_string(parsed_json["followers"].get<long long>()), left_w));
  left_column.push_back(pad(" Repos: " + std::to_string(parsed_json["repoCount"].get<long long>()), left_w));
  left_column.push_back(pad(" Forks: " + std::to_string(parsed_json["forks"].get<long long>()), left_w));
  left_column.push_back(pad(" Open Issues: " + std::to_string(parsed_json["openIssues"].get<long long>()), left_w));
  left_column.push_back(pad(" Closed Issues: " + std::to_string(parsed_json["closedIssues"].get<long long>()), left_w));
  left_column.push_back(repeat(" ", left_w));

  int right_w = get_terminal_width() - 8 - left_w;

  std::vector<std::string> right_column;
  right_column.push_back(repeat(" ", right_w));
  right_column.push_back(pad(" Repositories", right_w));
  right_column.push_back(repeat(" ", right_w));
  for (auto &project : parsed_json["repos"])
  {
    right_column.push_back(pad(" " + fg_cyan + project["name"].get<std::string>() + " : " + reset +
                                   "Stars: " + std::to_string(project["stars"].get<long long>()) +
                                   " Forks: " + std::to_string(project["forksCount"].get<long long>()) + 
                                  " Issues: " + std::to_string(project["issuesCount"].get<long long>()),
                               right_w));
    for (auto &issue : project["issues"])
    {
      if (issue.value("state", "") != "OPEN")
        continue;
      right_column.push_back(pad("    " + bold + issue["title"].get<std::string>() + reset, right_w));
      right_column.push_back(pad("    " + italic + issue["url"].get<std::string>() + reset, right_w));
    }
  }

  size_t rows = left_column.size();
  if (right_column.size() > rows)
    rows = right_column.size();

  std::string empty_left(left_w + 2, ' ');

  for (size_t i = 0; i < rows; i++)
  {
    if (i < left_column.size())
      std::cout << left_column[i];
    else
      std::cout << empty_left;

    std::cout << "  ";

    if (i < right_column.size())
      std::cout << right_column[i];

    std::cout << "\n";
  }
}

int main(int argc, char *argv[])
{
#ifdef _WIN32
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCP(CP_UTF8);
#endif

  if (argc < 2)
  {
    std::cerr << "Usage: meowgit USERNAME" << std::endl;
    return 1;
  }
  std::string username = argv[1];

  char *token = std::getenv("GITHUB_TOKEN");
  if (!token)
  {
    std::cerr << "Set GITHUB_TOKEN in env" << std::endl;
    return 1;
  }

  std::filesystem::path cache_path = std::filesystem::temp_directory_path() / ("meowgit_" + username + ".json");

  nlohmann::json github_json;
  get_json(cache_path, github_json, username, token);
  print_dashboard(parse_github_json(github_json), username);

  return 0;
}
