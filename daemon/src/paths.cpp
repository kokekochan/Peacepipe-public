#include "paths.h"

#include "peacepipe/ipc_client.h"

namespace peacepipe {
QString defaultSocketPath() {
    return IpcClient::defaultSocketPath();
}
} // namespace peacepipe