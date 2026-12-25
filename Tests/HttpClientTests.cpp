#include "TestFramework.h"

#include "Core/HttpClient.h"
#include "Core/String.h"

namespace HarmonyMcp {

TEST_CASE(HttpInvalidAddress) {
    const HttpResult result = PostJson(String("nothing"), String("{}"), 3000, 1024 * 1024, nullptr);
    CHECK(!result.succeeded);
    CHECK_INTEGER(result.statusCode, 0);
    CHECK(result.problem.StartsWith(String("The address is not valid")));
}

TEST_CASE(HttpNoServer) {
    const HttpResult result = PostJson(String("http://127.0.0.1:9/x"), String("{}"), 3000, 1024 * 1024, nullptr);
    CHECK(!result.succeeded);
    CHECK_INTEGER(result.statusCode, 0);
    CHECK(result.problem.StartsWith(String("The server could not be reached")));
}

}  // namespace HarmonyMcp
