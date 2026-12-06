from spain_fetch.build.forest import SPECIES_GROUPS, quadkey, quadkeys_for, species_group


def test_species_groups():
    assert species_group(23) == 1  # Pinus pinea
    assert species_group(26) == 1  # Pinus pinaster
    assert species_group(36) == 2  # Cupressus sempervirens
    assert species_group(238) == 3  # Juniperus phoenicea turbinata
    assert species_group(45) == 4 and species_group(46) == 4  # holm and cork oak
    assert species_group(43) == 5  # Quercus pyrenaica
    assert species_group(61) == 6 and species_group(264) == 6  # eucalyptus
    assert species_group(57) == 7  # Salix
    assert species_group(66) == 8  # Olea europaea
    assert species_group(469) == 9  # Phoenix canariensis
    assert species_group(71) == 10  # Fagus
    assert species_group(10) == 0 and species_group(None) == 0 and species_group("x") == 0
    assert set(SPECIES_GROUPS) == set(range(1, 11))
    assert {v[1] for v in SPECIES_GROUPS.values()} == {"conifer", "broadleaf"}


def test_quadkeys():
    assert quadkey(0, 0, 1) == "0" and quadkey(1, 1, 1) == "3"
    # Casa de Campo, Madrid, checked against the bucket listing
    assert quadkeys_for(-3.7501, 40.4199, -3.7499, 40.4201) == ["0331110121"]
    ks = quadkeys_for(-7.0, 37.1, -6.6, 37.4)
    assert len(ks) >= 2 and all(len(k) == 10 for k in ks)
