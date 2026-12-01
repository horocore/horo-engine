#include "Horo/Editor/DocumentRecoveryRecord.h"

int main() {
    const Horo::Editor::DocumentRecoveryRecord record{};
    return record.revision == 0 && !record.acceptedSource.exists && record.payload.empty() ? 0 : 1;
}
