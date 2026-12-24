#include "machinemodels.h"

#include "bengle/benglemodel.h"
#include "de1/de1model.h"

namespace {

struct Row {
    int number;
    const char* name;
};

constexpr Row kRows[] = {
    {1, "DE1"},
    {2, "DE1+"},
    {MachineModels::kDe1Pro, "DE1PRO"},
    {4, "DE1XL"},
    {5, "DE1CAFE"},
    {6, "DE1XXL"},
    {7, "DE1XXXL"},
};

// A range, so that a later variant needs no change here: isBengleModelValue in Decaid,
// is_bengle_model_value in de1app (de1_de1.tcl).
constexpr int kFirstBengle = 128;

}  // namespace

const MachineModel& MachineModels::forNumber(int number)
{
    static const De1Model de1;
    static const BengleModel bengle;
    if (number >= kFirstBengle) return bengle;
    return de1;
}

QString MachineModels::name(int number)
{
    for (const Row& row : kRows) {
        if (row.number == number) return QString::fromLatin1(row.name);
    }
    if (number >= kFirstBengle) return forNumber(number).name();
    return {};
}

QList<int> MachineModels::numbers()
{
    QList<int> numbers;
    for (const Row& row : kRows) numbers.append(row.number);
    numbers.append(kFirstBengle);
    return numbers;
}

bool MachineModels::isMachineBluetoothName(const QString& name)
{
    return name.startsWith(QLatin1String("DE1"), Qt::CaseInsensitive)
        || name.startsWith(QLatin1String("BENGLE"), Qt::CaseInsensitive);
}
