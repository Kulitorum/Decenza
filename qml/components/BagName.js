.pragma library

// A bag's name from its roasterName and coffeeName (a recipe's bean: pass recipe.bag).
// shortName: the coffee, else the roaster. fullName: "Roaster Coffee".
// shotFullName takes a shot map instead.

function shortName(bag) {
    bag = bag || ({})
    return String(bag.coffeeName || "") || String(bag.roasterName || "")
}

function fullName(bag) {
    bag = bag || ({})
    return (String(bag.roasterName || "").trim() + " " + String(bag.coffeeName || "").trim()).trim()
}

// A saved shot's bean, by the same rule (beanBrand is the roaster, beanType the coffee).
function shotFullName(shot) {
    shot = shot || ({})
    return fullName({ roasterName: shot.beanBrand, coffeeName: shot.beanType })
}
