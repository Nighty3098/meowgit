#include <iostream>
#include <cpr/cpr.h>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <chrono>
#include <cstdlib>
#include <fstream>

#ifdef _WIN32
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
        arr.push_back({{"title", n.value(field, "")}, {"url", n.value("url", "")}});
      return arr;
    };

    reposOut.push_back({{"name", r.value("name", "")},
                        {"url", r.value("url", "")},
                        {"stars", r.value("stargazerCount", 0LL)},
                        {"forksCount", r.value("forkCount", 0LL)},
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
  const std::string up_left = "┌";
  const std::string up_right = "┐";
  const std::string down_left = "└";
  const std::string down_right = "┘";
  const std::string h_line = "─";
  const std::string v_line = "│";
  const std::string t_left = "├";
  const std::string t_right = "┤";
  const std::string t_up = "┬";
  const std::string t_down = "┴";
  const std::string x_center = "┼";
  int left_column_width = username.length() + 10;

  auto repeat = [](const std::string &s, std::size_t n) {
    std::string out;
    out.reserve(s.size() * n);
    for (std::size_t i = 0; i < n; ++i)
      out += s;
    return out;
  };

  std::cout << up_left << repeat(h_line, (left_column_width)) << up_right << std::endl;
  std::cout << v_line << " " <<username << repeat(" ", (left_column_width - username.length()-1)) << v_line << std::endl;
  std::cout << t_left << repeat(h_line, left_column_width) << t_right << std::endl;
  std::cout << v_line << " Stars: " << parsed_json["stars"] << repeat(" ", (left_column_width - to_string(parsed_json["stars"]).length()-8)) << v_line << std::endl;
  std::cout << v_line << " Followers: " << parsed_json["followers"] << repeat(" ", (left_column_width - to_string(parsed_json["followers"]).length()-12)) << v_line << std::endl;
  std::cout << v_line << " Repos: " << parsed_json["repoCount"] << repeat(" ", (left_column_width - to_string(parsed_json["repoCount"]).length()-8)) << v_line << std::endl;
  std::cout << v_line << " Forks: " << parsed_json["forks"] << repeat(" ", (left_column_width - to_string(parsed_json["forks"]).length()-8)) << v_line << std::endl;
  std::cout << v_line << " Open Issues: " << parsed_json["openIssues"] << repeat(" ", (left_column_width - to_string(parsed_json["openIssues"]).length()-14)) << v_line << std::endl;
  std::cout << v_line << " Closed Issues: " << parsed_json["closedIssues"] << repeat(" ", (left_column_width - to_string(parsed_json["closedIssues"]).length()-16)) << v_line << std::endl;
  std::cout << down_left << repeat(h_line, (left_column_width)) << down_right << std::endl;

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

  long long stars = 0, forks = 0, openIssues = 0, closedIssues = 0, repoCount = 0;
  long long followers = 0, following = 0;
  bool hasNext = true;

  nlohmann::json github_json;
  get_json(cache_path, github_json, username, token);
  print_dashboard(parse_github_json(github_json), username);

  return 0;
}
