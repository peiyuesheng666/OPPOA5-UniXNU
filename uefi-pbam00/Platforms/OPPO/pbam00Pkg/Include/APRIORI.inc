# PCD bootstrap follows UniXNU/uefi-sheng@f8cd5789f33614fabee0901fbb512b050efbaa58
# Platforms/Xiaomi/shengPkg/Include/APRIORI.inc. Its DXE PcdLib DEPEX
# requires the protocol that PcdDxe itself produces; APRIORI breaks that cycle.
# Other PBAM00 drivers keep their own DEPEX. This is not a complete BDS profile.
APRIORI DXE {
  INF MdeModulePkg/Universal/PCD/Dxe/Pcd.inf
}
