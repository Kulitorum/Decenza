#include "machinemodels.h"

#include "de1/de1model.h"

namespace {

struct Row {
    int number;
    const char* name;
};

constexpr Row kRows[] = {
    {1, "DE1"},
    {2, "DE1+"},
    {3, "DE1PRO"},
    {4, "DE1XL"},
    {5, "DE1CAFE"},
    {6, "DE1XXL"},
    {7, "DE1XXXL"},
};

}  // namespace

const MachineModel& MachineModels::forNumber(int)
{
    static const De1Model de1;
    return de1;
}

QString MachineModels::name(int number)
{
    for (const Row& row : kRows) {
        if (row.number == number) return QString::fromLatin1(row.name);
    }
    return {};
}

bool MachineModels::isMachineBluetoothName(const QString& name)
{
    return name.startsWith(QLatin1String("DE1"), Qt::CaseInsensitive)
        || name.startsWith(QLatin1String("BENGLE"), Qt::CaseInsensitive);
}
