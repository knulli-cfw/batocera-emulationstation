#include "SysCalls.h"
#include <stdio.h>
#include <sys/wait.h>
#include <vector>
#include <algorithm>
#include <string>

static bool exitedSuccessfully(int status)
{
    return status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

bool SysCalls::execute(const char* cmd) {
    return exitedSuccessfully(system(cmd));
}

bool SysCalls::execute(const std::string cmd) {
    return execute(cmd.c_str());
}

std::string SysCalls::executeAndCatchOutput(const char* cmd) {
    char buffer[128];
    std::string result = "";
    FILE* pipe = popen(cmd, "r");
    if (!pipe)
        return {};
    try {
        while (fgets(buffer, sizeof buffer, pipe) != NULL) {
            result += buffer;
        }
    } catch (...) {
        pclose(pipe);
        throw;
    }
    if (!exitedSuccessfully(pclose(pipe)))
        return {};

    // Sanitize output by removing spaces, newlines, and carriage returns
    result.erase(std::remove(result.begin(), result.end(), ' '), result.cend());
    result.erase(std::remove(result.begin(), result.end(), '\r'), result.cend());
    result.erase(std::remove(result.begin(), result.end(), '\n'), result.cend());

    return result;
}

std::string SysCalls::executeAndCatchOutput(const std::string cmd) {
    return executeAndCatchOutput(cmd.c_str());
}

std::vector<std::string> SysCalls::executeAndCatchOutputCsv(const char* cmd) {
    std::string output = executeAndCatchOutput(cmd);
    if (output.empty()) {
        return std::vector<std::string>();
    }
    return split(output, ',');
}

std::vector<std::string> SysCalls::executeAndCatchOutputCsv(const std::string cmd) {
    return executeAndCatchOutputCsv(cmd.c_str());
}

std::vector<std::string> SysCalls::split(const std::string& str, char delimiter) {
    std::vector<std::string> tokens;
    size_t start = 0;
    size_t end = str.find(delimiter);
    
    while (end != std::string::npos) {
        tokens.push_back(str.substr(start, end - start));
        start = end + 1;
        end = str.find(delimiter, start);
    }
    
    tokens.push_back(str.substr(start));
    return tokens;
}
