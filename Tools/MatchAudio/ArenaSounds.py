"""Authored mono masters for arena mechanisms, special-ball drops and item supply."""
COMMON = (
    'PulseCharge PulseFire PulseHit PunchWindup PunchExtend PunchHit '
    'ElectricWallLoop ElectricDischarge ElectricFieldOpen ElectricFieldLoop '
    'VortexOpen GravityLoop GravityPulse OilSpread SlickContact HealFieldOpen '
    'HealingReceived ForecastRoll ForecastLock PortalEnter PortalExit PortalBlocked BallArrival'
).split()
PICKUPS = 'PickupWarning PickupHeal PickupEnergy PickupGuard PickupBoost'.split()
PICKUP_PROFILE = '/Game/Data/Pickups/DA_Arena_PickupSupply'
# Both pads send SupplyIncoming. The item pad supplies its own local profile.
SLOT_NAMES = {'PickupWarning': 'SupplyIncoming'}
MASTERS = set(COMMON + PICKUPS + ['SupplyIncoming'])

