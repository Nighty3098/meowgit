#include <iostream>
#include <cpr/cpr.h>
#include <nlohmann/json.hpp>

static const char* QUERY = R"(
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



int main(int argc, char *argv[]) {
    if (argc < 2) {
      std::cerr << "Usage: meowgit USERNAME" << std::endl;
      return 1;
    }

    std::string username = argv[1];
    std::cout << username << std::endl;

    char *token = std::getenv("GITHUB_TOKEN");
    if (!token) {
      std::cerr << "Set GITHUB_TOKEN in env" << std::endl;
    }

    return 0;
}
