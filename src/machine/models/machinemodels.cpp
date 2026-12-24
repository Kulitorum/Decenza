#include "machinemodels.h"

#include "de1/de1model.h"

namespace {

struct Row {
    int number;
    const char* name;
    // Whether a shot uploaded to Decent carries the name. 6 and 7 never have.
    bool uploaded;
};

constexpr Row kRows[] = {
    {1, "DE1",     true},
    {2, "DE1+",    true},
    {3, "DE1PRO",  true},
    {4, "DE1XL",   true},
    {5, "DE1CAFE", true},
    {6, "DE1XXL",  false},
    {7, "DE1XXXL", false},
};

const Row* rowFor(int number)
{
    for (const Row& row : kRows) {
        if (row.number == number) return &row;
    }
    return nullptr;
}

}  // namespace

const MachineModel& MachineModels::forNumber(int)
{
    static const De1Model de1;
    return de1;
}

QString MachineModels::name(int number)
{
    const Row* row = rowFor(number);
    return row ? QString::fromLatin1(row->name) : QString();
}

QString MachineModels::uploadName(int number)
{
    const Row* row = rowFor(number);
    return row && row->uploaded ? QString::fromLatin1(row->name) : QString();
}

bool MachineModels::isMachineBluetoothName(const QString& name)
{
    return name.startsWith(QLatin1String("DE1"), Qt::CaseInsensitive)
        || name.startsWith(QLatin1String("BENGLE"), Qt::CaseInsensitive);
}
