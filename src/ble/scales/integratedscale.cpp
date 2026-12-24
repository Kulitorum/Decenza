#include "integratedscale.h"

#include "ble/de1device.h"
#include "machine/models/machinemodel.h"

IntegratedScale::IntegratedScale(DE1Device* machine, QObject* parent)
    : ScaleDevice(parent), m_machine(machine)
{
    // The model is forgotten on disconnect, so this covers the machine leaving as well.
    connect(machine, &DE1Device::machineModelChanged, this, &IntegratedScale::followMachine);
    connect(machine, &DE1Device::shotSampleReceived, this, &IntegratedScale::onShotSample);
    followMachine();
}

bool IntegratedScale::isSimulated() const
{
    return m_machine->simulationMode();
}

void IntegratedScale::tare()
{
    m_machine->tareIntegratedScale();
}

void IntegratedScale::followMachine()
{
    // It only ever goes with its machine, which logs its own disconnect.
    markExpectedDisconnect();
    setConnected(m_machine->model().integratedScale() != nullptr);
}

void IntegratedScale::onShotSample(const ShotSample& sample)
{
    if (isConnected() && sample.weight)
        setWeight(*sample.weight, sample.weightFlow);
}
