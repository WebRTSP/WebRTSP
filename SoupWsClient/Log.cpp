#include "Log.h"

#include "Helpers/SpdLog.h"


const std::shared_ptr<spdlog::logger>& SoupWsClientLog() noexcept
{
    static std::shared_ptr<spdlog::logger> logger =
        CreateSpdLoggerSt("Soup Client");

    return logger;
}
