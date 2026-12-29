#include <algorithm>
#include <chrono>
#include <cpr/cpr.h>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <vector>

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

#define reset "\033[0m"
#define bold "\033[1m"
#define dim "\033[2m"
#define italic "\033[3m"
#define underline "\033[4m"
#define blink "\033[5m"
#define inverse "\033[7m"
#define hidden "\033[8m"
#define strikethrough "\033[9m"

#define fg_red "\033[31m"
#define fg_green "\033[32m"
#define fg_white "\033[37m"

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

int get_terminal_width() {
#if defined(_WIN32)
  CONSOLE_SCREEN_BUFFER_INFO csbi;
  if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi)) {
    return csbi.srWindow.Right - csbi.srWindow.Left + 1;
  }
#elif defined(__unix__) || defined(__APPLE__)
  struct winsize w;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &w) == 0 && w.ws_col > 0) {
    return w.ws_col;
  }
#endif
  return 80;
}

nlohmann::json get_github_json(const std::string &username,
                               const std::string &token) {
  json result, cursor = nullptr;

  do {
    json body = {{"query", QUERY},
                 {"variables", {{"login", username}, {"cursor", cursor}}}};
    auto r = cpr::Post(cpr::Url{"https://api.github.com/graphql"},
                       cpr::Header{{"Authorization", "Bearer " + token},
                                   {"User-Agent", "meowgit"}},
                       cpr::Body{body.dump()});

    if (r.status_code != 200)
      return {};
    json page = json::parse(r.text);
    if (page.contains("errors"))
      return {};

    if (result.empty())
      result = page;
    else {
      auto &nodes = result["data"]["user"]["repositories"]["nodes"];
      for (auto &n : page["data"]["user"]["repositories"]["nodes"])
        nodes.push_back(n);
    }

    cursor = page["data"]["user"]["repositories"]["pageInfo"]["endCursor"];
  } while (cursor != nullptr);

  return result;
}

bool save_cache(const std::filesystem::path &cache_path,
                nlohmann::json &github_json) {
  std::ofstream file(cache_path);
  if (!file.is_open()) {
    return false;
  }
  file << github_json;
  file.flush();

  if (!file) {
    return false;
  }

  return true;
}

void get_json(const std::filesystem::path &cache_path,
              nlohmann::json &github_json, const std::string &username,
              const std::string &token) {
  if (std::filesystem::exists(cache_path)) {
    auto age = std::filesystem::file_time_type::clock::now() -
               std::filesystem::last_write_time(cache_path);
    if (age > std::chrono::hours(3)) {
      github_json = get_github_json(username, token);
      if (!save_cache(cache_path, github_json)) {
        std::cerr << "Error caching" << std::endl;
      }
    } else {
      std::ifstream file(cache_path);
      if (!file.is_open()) {
        github_json = get_github_json(username, token);
        if (!save_cache(cache_path, github_json)) {
          std::cerr << "Error caching" << std::endl;
        }
      } else {
        std::string cache((std::istreambuf_iterator<char>(file)),
                          std::istreambuf_iterator<char>());
        github_json = nlohmann::json::parse(cache);
      }
    }
  } else {
    github_json = get_github_json(username, token);
    if (!save_cache(cache_path, github_json)) {
      std::cerr << "Error caching" << std::endl;
    }
  }
}
nlohmann::json parse_github_json(const nlohmann::json &github_json) {
  using json = nlohmann::json;
  const auto &user = github_json.at("data").at("user");
  const auto &repos = user.at("repositories");

  long long stars = 0, forks = 0, openIssues = 0, closedIssues = 0;
  json reposOut = json::array();

  for (const auto &r : repos.value("nodes", json::array())) {
    stars += r.value("stargazerCount", 0LL);
    forks += r.value("forkCount", 0LL);
    if (r.contains("openIssues"))
      openIssues += r["openIssues"].value("totalCount", 0LL);
    if (r.contains("closedIssues"))
      closedIssues += r["closedIssues"].value("totalCount", 0LL);

    auto items = [&](const char *key, const char *field) {
      json arr = json::array();
      for (const auto &n :
           r.value(key, json::object()).value("nodes", json::array())) {
        json item = {{"title", n.value(field, "")},
                     {"url", n.value("url", "")}};
        if (n.contains("state"))
          item["state"] = n.value("state", "");
        arr.push_back(item);
      }
      return arr;
    };

    reposOut.push_back(
        {{"name", r.value("name", "")},
         {"url", r.value("url", "")},
         {"stars", r.value("stargazerCount", 0LL)},
         {"forksCount", r.value("forkCount", 0LL)},
         {"issuesCount",
          r.value("openIssues", json::object()).value("totalCount", 0LL)},
         {"issues", items("issues", "title")},
         {"forks", items("forks", "nameWithOwner")},
         {"pullRequests", items("pullRequests", "title")}});
  }

  return {{"followers", user.at("followers").at("totalCount").get<long long>()},
          {"following", user.at("following").at("totalCount").get<long long>()},
          {"repoCount", repos.at("totalCount").get<long long>()},
          {"stars", stars},
          {"forks", forks},
          {"openIssues", openIssues},
          {"closedIssues", closedIssues},
          {"repos", std::move(reposOut)}};
}

void enableVirtualTerminal() {
#ifdef _WIN32
  HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
  if (hOut == INVALID_HANDLE_VALUE)
    return;

  DWORD dwMode = 0;
  if (!GetConsoleMode(hOut, &dwMode))
    return;

  dwMode |= ENABLE_VIRTUAL_TERMINAL_PROCESSING;
  SetConsoleMode(hOut, dwMode);
#endif
}

std::string makeLink(const std::string &url, const std::string &text) {
  return "\033]8;;" + url + "\033\\" + text + "\033]8;;\033\\";
}

void print_dashboard(const nlohmann::json &parsed_json,
                     const std::string &username) {
  std::cout << "\n"
            << username
            << "\n\nStars: " +
                   std::to_string(parsed_json["stars"].get<long long>());
  std::cout << " | Followers: " +
                   std::to_string(parsed_json["followers"].get<long long>());
  std::cout << " | Repos: " +
                   std::to_string(parsed_json["repoCount"].get<long long>());
  std::cout << " | Forks: " +
                   std::to_string(parsed_json["forks"].get<long long>());
  std::cout << " | Open Issues: " +
                   std::to_string(parsed_json["openIssues"].get<long long>());
  std::cout << " | Closed Issues: " +
                   std::to_string(parsed_json["closedIssues"].get<long long>())
            << "\n"
            << std::endl;

  std::cout << "Repos: \n" << std::endl;
  for (auto &project : parsed_json["repos"]) {

    long long issuesCount = (project["issuesCount"].get<long long>());
    long long forksCount = (project["forksCount"].get<long long>());

    std::cout << bold << " + " << project["name"].get<std::string>() << ": "
              << "Stars: " << std::to_string(project["stars"].get<long long>())
              << " Forks: " << std::to_string(forksCount)
              << " Issues: " << std::to_string(issuesCount) << reset << reset
              << std::endl;
    if (issuesCount > 0) {
      std::cout << fg_red << "       Issues: " << reset << std::endl;

      for (auto &issue : project["issues"]) {
        if (issue.value("state", "") != "OPEN")
          continue;
        std::cout << "           " << italic
                  << makeLink(issue["url"].get<std::string>(),
                              issue["title"].get<std::string>())
                  << reset << std::endl;
      }
    }
    if (forksCount > 0) {
      std::cout << fg_green << "       Forks: " << reset << std::endl;
      for (auto &fork : project["forks"]) {
        std::cout << "           " << italic
                  << makeLink(fork["url"].get<std::string>(),
                              fork["title"].get<std::string>())
                  << reset << std::endl;
      }
    }
    std::cout << std::endl;
  }
}

std::string get_command_output(const char *cmd) {
  char buf[128]{};
  if (FILE *p = popen(cmd, "r")) {
    if (fgets(buf, sizeof(buf), p)) {
      buf[strcspn(buf, "\r\n")] = 0;
    }
    pclose(p);
  }

  return buf;
}

int main(int argc, char *argv[]) {
#ifdef _WIN32
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCP(CP_UTF8);
  enableVirtualTerminal();
#endif

  std::string username = "";

  if (argc < 2) {
    username = (get_command_output(
        "gh auth status | grep 'Logged in' | awk '{print $7}'"));
  } else {
    username = argv[1];
  }

  if (username == "") {
    std::cerr << "Usage: meowgit USERNAME" << std::endl;
    return 1;
  }

  const char *env_token = std::getenv("GITHUB_TOKEN");
  std::string token =
      env_token ? env_token : get_command_output("gh auth token");

  if (token.empty()) {
    std::cerr << "Set GITHUB_TOKEN in env\n";
    return 1;
  }

  std::filesystem::path cache_path = std::filesystem::temp_directory_path() /
                                     ("meowgit_" + username + ".json");

  nlohmann::json github_json;
  get_json(cache_path, github_json, username, token);
  print_dashboard(parse_github_json(github_json), username);

  return 0;
}
