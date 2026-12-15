// Unit conversions for the calculator: CalcUnitCatalog, UnitCategory, CalcUnits' conversion rules and
// UnitDef from Tinycast. AGPL-3.0, as Tinycast. Pure: constexpr tables, no startup heap.
// shortcut: no compound-unit arithmetic ("1 kg/m3 to g/cm3"), timespans, mixed pairs or currency;
// port CalcUnitExpression and CalcQuantity when those are wanted.
#pragma once
// Included by calc.h after calc::Result and calc::detail; tests include calc.h first.

#include <cmath>
#include <cwctype>
#include <optional>
#include <string>
#include <string_view>

namespace units {

enum class Category {
    length, weight, temperature, time, area, volume, digitalStorage, angle, speed, pressure, dataRate,
    acceleration, force, energy, power, frequency, electricCurrent, voltage, resistance, electricCharge,
    volumeFlow, capacitance, inductance, conductance, magneticFlux, magneticFluxDensity, torque, substance,
    fuelEconomy, fuelConsumption, pixels, pixelArea, pixelDensity, compound
};

struct UnitRecord {
    const wchar_t* symbol;
    const wchar_t* name;
    Category category;
    double factor;
    double offset;
    const wchar_t* aliases;  // comma-separated, as upstream's catalog
};

inline constexpr UnitRecord kTable[] = {
        // length
        {L"mm", L"Millimeters", Category::length, 0.001, 0.0, L"mm,millimeter,millimeters,millimetre,millimetres"},
        {L"cm", L"Centimeters", Category::length, 0.01, 0.0, L"cm,centimeter,centimeters,centimetre,centimetres"},
        {L"dm", L"Decimeters", Category::length, 0.1, 0.0, L"dm,decimeter,decimeters,decimetre,decimetres"},
        {L"m", L"Meters", Category::length, 1.0, 0.0, L"m,meter,meters,metre,metres"},
        {L"km", L"Kilometers", Category::length, 1000.0, 0.0, L"km,kilometer,kilometers,kilometre,kilometres"},
        {L"in", L"Inches", Category::length, 0.0254, 0.0, L"in,inch,inches"},
        {L"ft", L"Feet", Category::length, 0.3048, 0.0, L"ft,foot,feet"},
        {L"yd", L"Yards", Category::length, 0.9144, 0.0, L"yd,yard,yards"},
        {L"mi", L"Miles", Category::length, 1609.344, 0.0, L"mi,mile,miles"},
        {L"nmi", L"Nautical Miles", Category::length, 1852.0, 0.0, L"nmi,nauticalmile,nauticalmiles,nautical mile,nautical miles"},
        {L"ly", L"Light Years", Category::length, 9460730472580800.0, 0.0, L"ly,lightyear,lightyears,light year,light years"},
        {L"pc", L"Parsecs", Category::length, 3.0856775814913673e16, 0.0, L"pc,parsec,parsecs"},
        {L"au", L"Astronomical Units", Category::length, 149597870700.0, 0.0, L"au,astronomical unit,astronomical units"},
        {L"fathom", L"Fathoms", Category::length, 1.8288, 0.0, L"fathom,fathoms"},
        {L"furlong", L"Furlongs", Category::length, 201.168, 0.0, L"furlong,furlongs"},
        {L"Å", L"Ångströms", Category::length, 1e-10, 0.0, L"å,angstrom,angstroms,ångström,ångströms"},
        {L"µm", L"Micrometers", Category::length, 1e-06, 0.0, L"µm,μm,um,micron,microns,micrometer,micrometers,micrometre,micrometres"},
        {L"ch", L"Chains", Category::length, 20.1168, 0.0, L"ch,chain,chains"},
        {L"rod", L"Rods", Category::length, 5.0292, 0.0, L"rod,rods"},
        {L"league", L"Leagues", Category::length, 4828.032, 0.0, L"league,leagues"},
        {L"ls", L"Light Seconds", Category::length, 299792458.0, 0.0, L"ls,light second,light seconds,lightsecond,lightseconds"},
        // pixels
        {L"px", L"Pixels", Category::pixels, 1.0, 0.0, L"px,pixel,pixels"},
        {L"rem", L"REM", Category::pixels, 16.0, 0.0, L"rem,rems"},
        {L"em", L"EM", Category::pixels, 16.0, 0.0, L"em,ems"},
        // pixelArea
        {L"px²", L"Square Pixels", Category::pixelArea, 1.0, 0.0, L"px2"},
        // pixelDensity
        {L"ppi", L"Pixels per Inch", Category::pixelDensity, 39.37007874015748, 0.0, L"ppi,px/in,px/inch,px/inches,pixels/inch"},
        {L"px/cm", L"Pixels per Centimeter", Category::pixelDensity, 100.0, 0.0, L"px/cm"},
        {L"px/mm", L"Pixels per Millimeter", Category::pixelDensity, 1000.0, 0.0, L"px/mm"},
        {L"px/m", L"Pixels per Meter", Category::pixelDensity, 1.0, 0.0, L"px/m"},
        // weight
        {L"mg", L"Milligrams", Category::weight, 1e-06, 0.0, L"mg,milligram,milligrams"},
        {L"g", L"Grams", Category::weight, 0.001, 0.0, L"g,gram,grams"},
        {L"kg", L"Kilograms", Category::weight, 1.0, 0.0, L"kg,kilogram,kilograms,kilo,kilos"},
        {L"oz", L"Ounces", Category::weight, 0.028349523125, 0.0, L"oz,ounce,ounces"},
        {L"lb", L"Pounds", Category::weight, 0.45359237, 0.0, L"lb,lbs,pound,pounds"},
        {L"t", L"Tonnes", Category::weight, 1000.0, 0.0, L"t,ton,tons,tonne,tonnes"},
        {L"ct", L"Carats", Category::weight, 0.0002, 0.0, L"ct,carat,carats"},
        {L"ozt", L"Troy Ounces", Category::weight, 0.0311034768, 0.0, L"ozt,troy ounce,troy ounces,troy oz"},
        {L"st", L"Stone", Category::weight, 6.35029318, 0.0, L"st,stone"},
        {L"short ton", L"US Tons", Category::weight, 907.18474, 0.0, L"shortton,uston"},
        {L"long ton", L"UK Tons", Category::weight, 1016.0469088, 0.0, L"longton,ukton"},
        {L"gr", L"Grains", Category::weight, 6.479891e-05, 0.0, L"grain,grains"},
        {L"dwt", L"Pennyweights", Category::weight, 0.00155517384, 0.0, L"dwt,pennyweight,pennyweights"},
        {L"slug", L"Slugs", Category::weight, 14.593902937206364, 0.0, L"slug,slugs"},
        {L"Da", L"Daltons", Category::weight, 1.6605390666e-27, 0.0, L"Da,dalton,daltons,amu"},
        {L"cwt", L"Hundredweight", Category::weight, 45.359237, 0.0, L"cwt,hundredweight"},
        // temperature
        {L"°C", L"Celsius", Category::temperature, 1.0, 273.15, L"c,°c,ºc,celsius,centigrade"},
        {L"°F", L"Fahrenheit", Category::temperature, 0.5555555555555556, 255.3722222222222, L"f,°f,ºf,fahrenheit"},
        {L"K", L"Kelvin", Category::temperature, 1.0, 0.0, L"k,kelvin,kelvins"},
        // time
        {L"ms", L"Milliseconds", Category::time, 0.001, 0.0, L"ms,millisecond,milliseconds"},
        {L"s", L"Seconds", Category::time, 1.0, 0.0, L"s,sec,secs,second,seconds"},
        {L"min", L"Minutes", Category::time, 60.0, 0.0, L"min,mins,minute,minutes"},
        {L"hr", L"Hours", Category::time, 3600.0, 0.0, L"h,hr,hrs,hour,hours"},
        {L"day", L"Days", Category::time, 86400.0, 0.0, L"d,day,days"},
        {L"week", L"Weeks", Category::time, 604800.0, 0.0, L"wk,week,weeks"},
        {L"mo", L"Months", Category::time, 2629746.0, 0.0, L"mo,month,months"},
        {L"yr", L"Years", Category::time, 31556952.0, 0.0, L"yr,year,years"},
        {L"fortnight", L"Fortnights", Category::time, 1209600.0, 0.0, L"fortnight,fortnights"},
        {L"decade", L"Decades", Category::time, 315569520.0, 0.0, L"decade,decades"},
        {L"century", L"Centuries", Category::time, 3155695200.0, 0.0, L"century,centuries"},
        {L"millennium", L"Millennia", Category::time, 31556952000.0, 0.0, L"millennium,millennia,millenniums"},
        {L"workdays", L"Workdays", Category::time, 28800.0, 0.0, L"workday,workdays,businessday,businessdays"},
        // area
        {L"mm²", L"Square Millimeters", Category::area, 1e-06, 0.0, L"mm2,sqmm,sq mm,square millimeter,square millimeters,square millimetre,square millimetres"},
        {L"cm²", L"Square Centimeters", Category::area, 0.0001, 0.0, L"cm2,sqcm,sq cm,square centimeter,square centimeters,square centimetre,square centimetres"},
        {L"dm²", L"Square Decimeters", Category::area, 0.01, 0.0, L"dm2,sqdm"},
        {L"m²", L"Square Meters", Category::area, 1.0, 0.0, L"m2,sqm,sq m,square meter,square meters,square metre,square metres"},
        {L"km²", L"Square Kilometers", Category::area, 1000000.0, 0.0, L"km2,sqkm,sq km,square kilometer,square kilometers,square kilometre,square kilometres"},
        {L"in²", L"Square Inches", Category::area, 0.00064516, 0.0, L"in2,sqin,sq in,square inch,square inches"},
        {L"ft²", L"Square Feet", Category::area, 0.09290304, 0.0, L"ft2,sqft,sq ft,square foot,square feet"},
        {L"yd²", L"Square Yards", Category::area, 0.83612736, 0.0, L"yd2,sqyd,sq yd,square yard,square yards"},
        {L"mi²", L"Square Miles", Category::area, 2589988.110336, 0.0, L"mi2,sqmi,sq mi,square mile,square miles"},
        {L"acre", L"Acres", Category::area, 4046.8564224, 0.0, L"acre,acres"},
        {L"ha", L"Hectares", Category::area, 10000.0, 0.0, L"ha,hectare,hectares"},
        // volume
        {L"mL", L"Milliliters", Category::volume, 1e-06, 0.0, L"ml,milliliter,milliliters,millilitre,millilitres"},
        {L"µL", L"Microliters", Category::volume, 1e-09, 0.0, L"ul,µl,μl,microliter,microliters,microlitre,microlitres"},
        {L"cL", L"Centiliters", Category::volume, 1e-05, 0.0, L"cl,centiliter,centiliters,centilitre,centilitres"},
        {L"dL", L"Deciliters", Category::volume, 0.0001, 0.0, L"dl,deciliter,deciliters,decilitre,decilitres"},
        {L"L", L"Liters", Category::volume, 0.001, 0.0, L"l,liter,liters,litre,litres"},
        {L"kL", L"Kiloliters", Category::volume, 1.0, 0.0, L"kl,kiloliter,kiloliters,kilolitre,kilolitres"},
        {L"ML", L"Megaliters", Category::volume, 1000.0, 0.0, L"megaliter,megaliters,megalitre,megalitres"},
        {L"metric cup", L"Metric Cups", Category::volume, 0.00025, 0.0, L"metric cup,metric cups"},
        {L"bu", L"Bushels", Category::volume, 0.03523907016688, 0.0, L"bu,bushel,bushels"},
        {L"bbl", L"Barrels", Category::volume, 0.158987294928, 0.0, L"bbl,barrel,barrels"},
        {L"acre ft", L"Acre-Feet", Category::volume, 1233.48183754752, 0.0, L"acre foot,acre feet"},
        {L"cup", L"Cups", Category::volume, 0.0002365882365, 0.0, L"cup,cups"},
        {L"tbsp", L"Tablespoons", Category::volume, 1.478676478125e-05, 0.0, L"tbsp,tablespoon,tablespoons"},
        {L"tsp", L"Teaspoons", Category::volume, 4.92892159375e-06, 0.0, L"tsp,teaspoon,teaspoons"},
        {L"gal", L"Gallons", Category::volume, 0.003785411784, 0.0, L"gal,gallon,gallons"},
        {L"qt", L"Quarts", Category::volume, 0.000946352946, 0.0, L"qt,quart,quarts"},
        {L"pt", L"Pints", Category::volume, 0.000473176473, 0.0, L"pt,pint,pints"},
        {L"fl oz", L"Fluid Ounces", Category::volume, 2.95735295625e-05, 0.0, L"floz,fl oz"},
        {L"mm³", L"Cubic Millimeters", Category::volume, 1e-09, 0.0, L"mm3"},
        {L"cm³", L"Cubic Centimeters", Category::volume, 1e-06, 0.0, L"cm3,cc,cubic centimeter,cubic centimeters,cubic centimetre,cubic centimetres"},
        {L"dm³", L"Cubic Decimeters", Category::volume, 0.001, 0.0, L"dm3"},
        {L"m³", L"Cubic Meters", Category::volume, 1.0, 0.0, L"m3,cu m,cubic meter,cubic meters,cubic metre,cubic metres"},
        {L"in³", L"Cubic Inches", Category::volume, 1.6387064e-05, 0.0, L"in3,cu in,cubic inch,cubic inches"},
        {L"ft³", L"Cubic Feet", Category::volume, 0.028316846592, 0.0, L"ft3,cu ft,cubic foot,cubic feet"},
        {L"yd³", L"Cubic Yards", Category::volume, 0.764554857984, 0.0, L"yd3,cu yd,cubic yard,cubic yards"},
        {L"km³", L"Cubic Kilometers", Category::volume, 1000000000.0, 0.0, L"km3,cubic km,cubic kilometer,cubic kilometers,cubic kilometre,cubic kilometres"},
        {L"mi³", L"Cubic Miles", Category::volume, 4168181825.440579584, 0.0, L"mi3,cubic mi,cubic mile,cubic miles"},
        {L"gill", L"Gills", Category::volume, 0.00011829411825, 0.0, L"gill,gills"},
        {L"cord", L"Cords", Category::volume, 3.624556363776, 0.0, L"cord,cords"},
        {L"shot", L"Shots", Category::volume, 4.436029434375e-05, 0.0, L"shot,shots,jigger,jiggers"},
        // volumeFlow
        {L"L/s", L"Liters per Second", Category::volumeFlow, 0.001, 0.0, L"l/s,l/sec"},
        {L"L/min", L"Liters per Minute", Category::volumeFlow, 1.6666666666666667e-05, 0.0, L"l/min,lpm"},
        {L"L/h", L"Liters per Hour", Category::volumeFlow, 2.7777777777777776e-07, 0.0, L"l/h,l/hr,lph"},
        {L"m³/s", L"Cubic Meters per Second", Category::volumeFlow, 1.0, 0.0, L"m3/s,m3/sec"},
        {L"m³/h", L"Cubic Meters per Hour", Category::volumeFlow, 0.0002777777777777778, 0.0, L"m3/h,m3/hr"},
        {L"gal/min", L"Gallons per Minute", Category::volumeFlow, 6.30901964e-05, 0.0, L"gal/min,gpm"},
        // fuelEconomy
        {L"km/L", L"Kilometers per Liter", Category::fuelEconomy, 1000000.0, 0.0, L"km/l"},
        {L"mpg", L"Miles per Gallon", Category::fuelEconomy, 425143.707430272, 0.0, L"mpg"},
        // fuelConsumption
        {L"L/100km", L"Liters per 100 Kilometers", Category::fuelConsumption, 1e-08, 0.0, L"l/100km"},
        // digitalStorage
        {L"bit", L"Bits", Category::digitalStorage, 0.125, 0.0, L"bit,bits"},
        {L"nibble", L"Nibbles", Category::digitalStorage, 0.5, 0.0, L"nibble,nibbles"},
        {L"B", L"Bytes", Category::digitalStorage, 1.0, 0.0, L"b,byte,bytes"},
        {L"kB", L"Kilobytes", Category::digitalStorage, 1000.0, 0.0, L"kb,kilobyte,kilobytes"},
        {L"MB", L"Megabytes", Category::digitalStorage, 1000000.0, 0.0, L"mb,megabyte,megabytes"},
        {L"GB", L"Gigabytes", Category::digitalStorage, 1000000000.0, 0.0, L"gb,gigabyte,gigabytes"},
        {L"TB", L"Terabytes", Category::digitalStorage, 1000000000000.0, 0.0, L"tb,terabyte,terabytes"},
        {L"PB", L"Petabytes", Category::digitalStorage, 1000000000000000.0, 0.0, L"pb,petabyte,petabytes"},
        {L"KiB", L"Kibibytes", Category::digitalStorage, 1024.0, 0.0, L"kib,kibibyte,kibibytes"},
        {L"MiB", L"Mebibytes", Category::digitalStorage, 1048576.0, 0.0, L"mib,mebibyte,mebibytes"},
        {L"GiB", L"Gibibytes", Category::digitalStorage, 1073741824.0, 0.0, L"gib,gibibyte,gibibytes"},
        {L"TiB", L"Tebibytes", Category::digitalStorage, 1099511627776.0, 0.0, L"tib,tebibyte,tebibytes"},
        {L"PiB", L"Pebibytes", Category::digitalStorage, 1125899906842624.0, 0.0, L"pib,pebibyte,pebibytes"},
        {L"EB", L"Exabytes", Category::digitalStorage, 1e18, 0.0, L"eb,exabyte,exabytes"},
        {L"EiB", L"Exbibytes", Category::digitalStorage, 1152921504606846976.0, 0.0, L"eib,exbibyte,exbibytes"},
        {L"ZB", L"Zettabytes", Category::digitalStorage, 1e21, 0.0, L"zb,zettabyte,zettabytes"},
        {L"YB", L"Yottabytes", Category::digitalStorage, 1e24, 0.0, L"yb,yottabyte,yottabytes"},
        // angle
        {L"rad", L"Radians", Category::angle, 1.0, 0.0, L"rad,radian,radians"},
        {L"deg", L"Degrees", Category::angle, 0.017453292519943295, 0.0, L"deg,degree,degrees,°"},
        {L"grad", L"Gradians", Category::angle, 0.015707963267948967, 0.0, L"grad,grads,gradian,gradians,gon"},
        {L"arcmin", L"Arcminutes", Category::angle, 0.0002908882086657216, 0.0, L"arcmin,arcminute,arcminutes"},
        {L"arcsec", L"Arcseconds", Category::angle, 4.84813681109536e-06, 0.0, L"arcsec,arcsecond,arcseconds"},
        {L"turn", L"Turns", Category::angle, 6.283185307179586, 0.0, L"turn,turns,rev,revolution,revolutions"},
        // speed
        {L"m/s", L"Meters per Second", Category::speed, 1.0, 0.0, L"mps,m/s,m/sec"},
        {L"km/h", L"Kilometers per Hour", Category::speed, 0.2777777777777778, 0.0, L"kmh,kph,km/h,km/hr,kmph"},
        {L"mph", L"Miles per Hour", Category::speed, 0.44704, 0.0, L"mph,mi/h,mi/hr"},
        {L"ft/s", L"Feet per Second", Category::speed, 0.3048, 0.0, L"fps,ft/s,ft/sec"},
        {L"kn", L"Knots", Category::speed, 0.5144444444444445, 0.0, L"kn,knot,knots"},
        {L"km/s", L"Kilometers per Second", Category::speed, 1000.0, 0.0, L"km/s,km/sec"},
        {L"mach", L"Mach", Category::speed, 340.29, 0.0, L"mach"},
        {L"in/s", L"Inches per Second", Category::speed, 0.0254, 0.0, L"ips,in/s"},
        {L"ft/min", L"Feet per Minute", Category::speed, 0.00508, 0.0, L"fpm,ft/min"},
        // pressure
        {L"Pa", L"Pascals", Category::pressure, 1.0, 0.0, L"pa,pascal,pascals"},
        {L"hPa", L"Hectopascals", Category::pressure, 100.0, 0.0, L"hpa"},
        {L"kPa", L"Kilopascals", Category::pressure, 1000.0, 0.0, L"kpa"},
        {L"bar", L"Bar", Category::pressure, 100000.0, 0.0, L"bar,bars"},
        {L"mbar", L"Millibar", Category::pressure, 100.0, 0.0, L"mbar,millibar,millibars"},
        {L"psi", L"PSI", Category::pressure, 6894.757293168, 0.0, L"psi"},
        {L"atm", L"Atmospheres", Category::pressure, 101325.0, 0.0, L"atm,atmosphere,atmospheres"},
        {L"mmHg", L"Millimeters of Mercury", Category::pressure, 133.322387415, 0.0, L"mmhg"},
        {L"Torr", L"Torr", Category::pressure, 133.32236842105263, 0.0, L"torr"},
        {L"inHg", L"Inches of Mercury", Category::pressure, 3386.389, 0.0, L"inhg"},
        // dataRate
        {L"bps", L"Bits per Second", Category::dataRate, 0.125, 0.0, L"bps"},
        {L"Kbps", L"Kilobits per Second", Category::dataRate, 125.0, 0.0, L"kbps,kbit/s,kb/s"},
        {L"Mbps", L"Megabits per Second", Category::dataRate, 125000.0, 0.0, L"mbps,mbit/s,mb/s"},
        {L"Gbps", L"Gigabits per Second", Category::dataRate, 125000000.0, 0.0, L"gbps,gbit/s,gb/s"},
        {L"Tbps", L"Terabits per Second", Category::dataRate, 125000000000.0, 0.0, L"tbps,tbit/s,tb/s"},
        {L"Bps", L"Bytes per Second", Category::dataRate, 1.0, 0.0, L"Bps"},
        {L"kBps", L"Kilobytes per Second", Category::dataRate, 1000.0, 0.0, L"kBps,KBps"},
        {L"MBps", L"Megabytes per Second", Category::dataRate, 1000000.0, 0.0, L"MBps"},
        {L"GBps", L"Gigabytes per Second", Category::dataRate, 1000000000.0, 0.0, L"GBps"},
        {L"TBps", L"Terabytes per Second", Category::dataRate, 1000000000000.0, 0.0, L"TBps"},
        // acceleration
        {L"m/s²", L"Meters per Second Squared", Category::acceleration, 1.0, 0.0, L"m/s2,mps2"},
        {L"ft/s²", L"Feet per Second Squared", Category::acceleration, 0.3048, 0.0, L"ft/s2,fps2"},
        {L"gee", L"Standard Gravity", Category::acceleration, 9.80665, 0.0, L"gee,gforce,g-force"},
        // force
        {L"N", L"Newtons", Category::force, 1.0, 0.0, L"n,newton,newtons"},
        {L"dyn", L"Dynes", Category::force, 1e-05, 0.0, L"dyn,dyne,dynes"},
        {L"kgf", L"Kilograms Force", Category::force, 9.80665, 0.0, L"kgf,kp,kilogramforce"},
        // energy
        {L"J", L"Joules", Category::energy, 1.0, 0.0, L"j,joule,joules"},
        {L"kJ", L"Kilojoules", Category::energy, 1000.0, 0.0, L"kj,kilojoule,kilojoules"},
        {L"Wh", L"Watt Hours", Category::energy, 3600.0, 0.0, L"wh"},
        {L"mWh", L"Milliwatt Hours", Category::energy, 3.6, 0.0, L"mwh"},
        {L"kWh", L"Kilowatt Hours", Category::energy, 3600000.0, 0.0, L"kwh"},
        {L"MWh", L"Megawatt Hours", Category::energy, 3600000000.0, 0.0, L"MWh,megawatthour,megawatthours"},
        {L"GWh", L"Gigawatt Hours", Category::energy, 3600000000000.0, 0.0, L"GWh,gwh,gigawatthour,gigawatthours"},
        {L"TWh", L"Terawatt Hours", Category::energy, 3600000000000000.0, 0.0, L"TWh,twh,terawatthour,terawatthours"},
        {L"cal", L"Calories", Category::energy, 4.184, 0.0, L"cal,calorie,calories"},
        {L"kcal", L"Kilocalories", Category::energy, 4184.0, 0.0, L"kcal,kilocalorie,kilocalories"},
        {L"eV", L"Electronvolts", Category::energy, 1.602176634e-19, 0.0, L"ev,electronvolt,electronvolts"},
        {L"keV", L"Kiloelectronvolts", Category::energy, 1.602176634e-16, 0.0, L"kev"},
        {L"MeV", L"Megaelectronvolts", Category::energy, 1.602176634e-13, 0.0, L"mev"},
        {L"GeV", L"Gigaelectronvolts", Category::energy, 1.602176634e-10, 0.0, L"gev"},
        {L"erg", L"Ergs", Category::energy, 1e-07, 0.0, L"erg,ergs"},
        {L"thm", L"Therms", Category::energy, 105480400.0, 0.0, L"thm,therm,therms"},
        {L"ft·lbf", L"Foot-Pounds", Category::energy, 1.3558179483314004, 0.0, L"ftlb,ftlbf,foot pound,foot pounds"},
        {L"TNT", L"Tons of TNT", Category::energy, 4184000000.0, 0.0, L"tnt"},
        // power
        {L"W", L"Watts", Category::power, 1.0, 0.0, L"w,watt,watts"},
        {L"mW", L"Milliwatts", Category::power, 0.001, 0.0, L"mw,milliwatt,milliwatts"},
        {L"kW", L"Kilowatts", Category::power, 1000.0, 0.0, L"kw,kilowatt,kilowatts"},
        {L"MW", L"Megawatts", Category::power, 1000000.0, 0.0, L"MW,megawatt,megawatts"},
        {L"GW", L"Gigawatts", Category::power, 1000000000.0, 0.0, L"GW,gigawatt,gigawatts"},
        {L"PS", L"Metric Horsepower", Category::power, 735.49875, 0.0, L"PS,metric horsepower"},
        {L"BTU/h", L"BTU per Hour", Category::power, 0.29307107017222, 0.0, L"btu/h,btu/hr,btuh"},
        // electricCurrent
        {L"A", L"Amperes", Category::electricCurrent, 1.0, 0.0, L"a,amp,amps,ampere,amperes"},
        {L"mA", L"Milliamperes", Category::electricCurrent, 0.001, 0.0, L"ma,milliamp,milliamps,milliampere,milliamperes"},
        {L"MA", L"Megaamperes", Category::electricCurrent, 1000000.0, 0.0, L"MA,megaamp,megaamps"},
        {L"µA", L"Microamperes", Category::electricCurrent, 1e-06, 0.0, L"ua,µa,μa,microamp,microamps"},
        {L"kA", L"Kiloamperes", Category::electricCurrent, 1000.0, 0.0, L"kA,kiloamp,kiloamps,kiloampere,kiloamperes"},
        // voltage
        {L"V", L"Volts", Category::voltage, 1.0, 0.0, L"v,volt,volts"},
        {L"mV", L"Millivolts", Category::voltage, 0.001, 0.0, L"mv,millivolt,millivolts"},
        {L"kV", L"Kilovolts", Category::voltage, 1000.0, 0.0, L"kv,kilovolt,kilovolts"},
        {L"MV", L"Megavolts", Category::voltage, 1000000.0, 0.0, L"MV,megavolt,megavolts"},
        {L"µV", L"Microvolts", Category::voltage, 1e-06, 0.0, L"uv,µv,μv,microvolt,microvolts"},
        // resistance
        {L"Ω", L"Ohms", Category::resistance, 1.0, 0.0, L"ω,ohm,ohms"},
        {L"mΩ", L"Milliohms", Category::resistance, 0.001, 0.0, L"mω,milliohm,milliohms"},
        {L"kΩ", L"Kilohms", Category::resistance, 1000.0, 0.0, L"kω,kohm,kohms,kilohm,kilohms,kiloohm,kiloohms"},
        {L"MΩ", L"Megohms", Category::resistance, 1000000.0, 0.0, L"MΩ,megohm,megohms"},
        {L"µΩ", L"Microohms", Category::resistance, 1e-06, 0.0, L"µω,μω,microohm,microohms"},
        // electricCharge
        {L"As", L"Coulombs", Category::electricCharge, 1.0, 0.0, L"as,coulomb,coulombs"},
        {L"Ah", L"Ampere Hours", Category::electricCharge, 3600.0, 0.0, L"ah,amphour,amphours"},
        {L"mAh", L"Milliampere Hours", Category::electricCharge, 3.6, 0.0, L"mah,milliamphour,milliamphours"},
        {L"MAh", L"Megaampere Hours", Category::electricCharge, 3600000000.0, 0.0, L"MAh"},
        // frequency
        {L"Hz", L"Hertz", Category::frequency, 1.0, 0.0, L"hz,hertz"},
        {L"kHz", L"Kilohertz", Category::frequency, 1000.0, 0.0, L"khz,kilohertz"},
        {L"MHz", L"Megahertz", Category::frequency, 1000000.0, 0.0, L"mhz,megahertz"},
        {L"GHz", L"Gigahertz", Category::frequency, 1000000000.0, 0.0, L"ghz,gigahertz"},
        {L"bpm", L"Beats per Minute", Category::frequency, 0.016666666666666666, 0.0, L"bpm"},
        // volume
        {L"UK gal", L"UK Gallons", Category::volume, 0.00454609, 0.0, L"ukgal,ukgallon,ukgallons,imperial gallon,imperial gallons"},
        {L"UK qt", L"UK Quarts", Category::volume, 0.0011365225, 0.0, L"ukqt,ukquart,ukquarts,imperial quart,imperial quarts"},
        {L"UK pt", L"UK Pints", Category::volume, 0.00056826125, 0.0, L"ukpt,ukpint,ukpints,imperial pint,imperial pints"},
        {L"UK fl oz", L"UK Fluid Ounces", Category::volume, 2.84130625e-05, 0.0, L"ukfloz"},
        {L"UK tbsp", L"UK Tablespoons", Category::volume, 1.7758164062499998e-05, 0.0, L"uktbsp,imperial tablespoon,imperial tablespoons"},
        {L"UK tsp", L"UK Teaspoons", Category::volume, 5.919388020833333e-06, 0.0, L"uktsp,imperial teaspoon,imperial teaspoons"},
        // power
        {L"hp", L"Horsepower", Category::power, 745.6998715822702, 0.0, L"hp,horsepower"},
        // energy
        {L"BTU", L"British Thermal Units", Category::energy, 1055.05585262, 0.0, L"btu"},
        // frequency
        {L"rpm", L"Revolutions per Minute", Category::frequency, 0.016666666666666666, 0.0, L"rpm"},
        {L"rps", L"Revolutions per Second", Category::frequency, 1.0, 0.0, L"rps,rev/s"},
        {L"rad/s", L"Radians per Second", Category::frequency, 0.15915494309189535, 0.0, L"rad/s"},
        // force
        {L"lbf", L"Pounds Force", Category::force, 4.4482216152605, 0.0, L"lbf,poundforce"},
        {L"pdl", L"Poundals", Category::force, 0.138254954376, 0.0, L"pdl,poundal,poundals"},
        // pressure
        {L"ksi", L"KSI", Category::pressure, 6894757.293168, 0.0, L"ksi"},
        // capacitance
        {L"F", L"Farads", Category::capacitance, 1.0, 0.0, L"farad,farads"},
        {L"mF", L"Millifarads", Category::capacitance, 0.001, 0.0, L"mF,millifarad,millifarads"},
        {L"µF", L"Microfarads", Category::capacitance, 1e-06, 0.0, L"uf,µf,μf,microfarad,microfarads"},
        {L"nF", L"Nanofarads", Category::capacitance, 1e-09, 0.0, L"nf,nanofarad,nanofarads"},
        {L"pF", L"Picofarads", Category::capacitance, 1e-12, 0.0, L"pf,picofarad,picofarads"},
        // inductance
        {L"H", L"Henries", Category::inductance, 1.0, 0.0, L"henry,henries,henrys"},
        {L"mH", L"Millihenries", Category::inductance, 0.001, 0.0, L"mH,millihenry,millihenries,millihenrys"},
        {L"µH", L"Microhenries", Category::inductance, 1e-06, 0.0, L"uh,µh,μh,microhenry,microhenries,microhenrys"},
        // conductance
        {L"S", L"Siemens", Category::conductance, 1.0, 0.0, L"siemens"},
        {L"mS", L"Millisiemens", Category::conductance, 0.001, 0.0, L"millisiemens"},
        {L"µS", L"Microsiemens", Category::conductance, 1e-06, 0.0, L"microsiemens"},
        // magneticFlux
        {L"Wb", L"Webers", Category::magneticFlux, 1.0, 0.0, L"wb,weber,webers"},
        {L"mWb", L"Milliwebers", Category::magneticFlux, 0.001, 0.0, L"mwb,milliweber,milliwebers"},
        // magneticFluxDensity
        {L"T", L"Teslas", Category::magneticFluxDensity, 1.0, 0.0, L"tesla,teslas"},
        {L"mT", L"Milliteslas", Category::magneticFluxDensity, 0.001, 0.0, L"mT,millitesla,milliteslas"},
        {L"µT", L"Microteslas", Category::magneticFluxDensity, 1e-06, 0.0, L"µt,μt,microtesla,microteslas"},
        {L"G", L"Gauss", Category::magneticFluxDensity, 0.0001, 0.0, L"gauss"},
        // torque
        {L"N·m", L"Newton Meters", Category::torque, 1.0, 0.0, L"Nm,newtonmeter,newtonmeters,newton meter,newton meters,newton metre,newton metres"},
        {L"lb·ft", L"Pound Feet", Category::torque, 1.3558179483314004, 0.0, L"lbft,lb ft,lbf ft,pound foot,pound feet"},
        {L"lb·in", L"Pound Inches", Category::torque, 0.1129848290276167, 0.0, L"lbin"},
        {L"oz·in", L"Ounce Inches", Category::torque, 0.00706155176214271, 0.0, L"ozin"},
        // substance
        {L"mol", L"Moles", Category::substance, 1.0, 0.0, L"mol,mole,moles"},
        {L"mmol", L"Millimoles", Category::substance, 0.001, 0.0, L"mmol,millimole,millimoles"},
        {L"µmol", L"Micromoles", Category::substance, 1e-06, 0.0, L"umol,µmol,μmol,micromole,micromoles"},
        {L"nmol", L"Nanomoles", Category::substance, 1e-09, 0.0, L"nmol,nanomole,nanomoles"},
};

struct AutoTarget {
    const wchar_t* from;
    const wchar_t* to;
    bool compound;
};

inline constexpr AutoTarget kAutoTargets[] = {
        {L"mm", L"in", false},
        {L"cm", L"in", false},
        {L"m", L"ft", true},
        {L"km", L"mi", false},
        {L"dm", L"cm", false},
        {L"in", L"cm", false},
        {L"ft", L"m", false},
        {L"yd", L"m", false},
        {L"mi", L"km", false},
        {L"mg", L"g", false},
        {L"g", L"oz", false},
        {L"kg", L"lb", false},
        {L"oz", L"g", false},
        {L"lb", L"kg", false},
        {L"°C", L"f", false},
        {L"°F", L"c", false},
        {L"K", L"c", false},
        {L"ms", L"s", false},
        {L"s", L"ms", false},
        {L"min", L"s", false},
        {L"hr", L"min", false},
        {L"day", L"hr", false},
        {L"week", L"day", false},
        {L"mo", L"day", false},
        {L"yr", L"day", false},
        {L"workdays", L"hr", false},
        {L"mm²", L"in2", false},
        {L"cm²", L"in2", false},
        {L"m²", L"ft2", false},
        {L"km²", L"mi2", false},
        {L"in²", L"cm2", false},
        {L"ft²", L"m2", false},
        {L"yd²", L"m2", false},
        {L"mi²", L"km2", false},
        {L"acre", L"m2", false},
        {L"ha", L"acre", false},
        {L"dm²", L"cm2", false},
        {L"mL", L"floz", false},
        {L"L", L"gal", false},
        {L"cup", L"ml", false},
        {L"tbsp", L"ml", false},
        {L"tsp", L"ml", false},
        {L"gal", L"l", false},
        {L"qt", L"l", false},
        {L"pt", L"ml", false},
        {L"fl oz", L"ml", false},
        {L"cL", L"ml", false},
        {L"dL", L"ml", false},
        {L"mm³", L"ml", false},
        {L"cm³", L"ml", false},
        {L"dm³", L"l", false},
        {L"m³", L"l", false},
        {L"in³", L"ml", false},
        {L"ft³", L"l", false},
        {L"yd³", L"l", false},
        {L"L/s", L"l/min", false},
        {L"L/min", L"l/h", false},
        {L"L/h", L"l/min", false},
        {L"m³/s", L"l/s", false},
        {L"m³/h", L"l/min", false},
        {L"gal/min", L"l/min", false},
        {L"mpg", L"km/l", false},
        {L"km/L", L"mpg", false},
        {L"bit", L"b", false},
        {L"B", L"bit", false},
        {L"kB", L"kib", false},
        {L"MB", L"mib", false},
        {L"GB", L"gib", false},
        {L"TB", L"tib", false},
        {L"PB", L"tb", false},
        {L"KiB", L"kb", false},
        {L"MiB", L"mb", false},
        {L"GiB", L"gb", false},
        {L"TiB", L"tb", false},
        {L"deg", L"rad", false},
        {L"rad", L"deg", false},
        {L"grad", L"deg", false},
        {L"turn", L"deg", false},
        {L"arcmin", L"deg", false},
        {L"arcsec", L"deg", false},
        {L"km/h", L"mph", false},
        {L"mph", L"kmh", false},
        {L"m/s", L"kmh", false},
        {L"kn", L"kmh", false},
        {L"ft/s", L"mph", false},
        {L"bar", L"psi", false},
        {L"psi", L"bar", false},
        {L"atm", L"psi", false},
        {L"mbar", L"psi", false},
        {L"kPa", L"psi", false},
        {L"hPa", L"psi", false},
        {L"mmHg", L"psi", false},
        {L"Torr", L"psi", false},
        {L"Mbps", L"kbps", false},
        {L"Gbps", L"mbps", false},
        {L"Kbps", L"bps", false},
        {L"bps", L"kbps", false},
        {L"Tbps", L"gbps", false},
        {L"Bps", L"bps", false},
        {L"kBps", L"kbps", false},
        {L"MBps", L"mbps", false},
        {L"GBps", L"gbps", false},
        {L"TBps", L"tbps", false},
        {L"Wh", L"kwh", false},
        {L"mWh", L"wh", false},
        {L"kWh", L"wh", false},
        {L"MWh", L"kwh", false},
        {L"W", L"kw", false},
        {L"mW", L"w", false},
        {L"kW", L"w", false},
        {L"MW", L"kw", false},
        {L"A", L"ma", false},
        {L"mA", L"a", false},
        {L"µA", L"ma", false},
        {L"MA", L"a", false},
        {L"V", L"mv", false},
        {L"mV", L"v", false},
        {L"kV", L"v", false},
        {L"MV", L"kv", false},
        {L"Ω", L"kohm", false},
        {L"mΩ", L"ohm", false},
        {L"kΩ", L"ohm", false},
        {L"MΩ", L"kohm", false},
        {L"As", L"ah", false},
        {L"Ah", L"mah", false},
        {L"mAh", L"ah", false},
        {L"MAh", L"ah", false},
        {L"px", L"rem", false},
        {L"rem", L"px", false},
        {L"em", L"px", false},
        {L"ppi", L"px/cm", false},
        {L"px/cm", L"ppi", false},
        {L"px/mm", L"ppi", false},
        {L"px/m", L"ppi", false},
};

namespace detail {

struct Resolved {
    std::wstring symbol;
    Category category;
    double factor;
    double offset;
};

inline bool isAsciiLetter(wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z'); }

inline bool aliasMatch(const wchar_t* aliases, std::wstring_view name) {
    if (name.empty()) return false;
    const wchar_t first = name[0];
    const size_t n = name.size();
    const wchar_t* p = aliases;
    while (*p) {
        const wchar_t* start = p;
        while (*p && *p != L',') ++p;
        if ((size_t)(p - start) == n && *start == first && std::wstring_view(start, n) == name) return true;
        if (*p == L',') ++p;
    }
    return false;
}

inline wchar_t lowerChar(wchar_t c) {
    if (c >= L'A' && c <= L'Z') return (wchar_t)(c - L'A' + L'a');
    switch (c) {
    case 0x00C5: return 0x00E5;  // Å -> å
    case 0x039C: return 0x03BC;  // Μ -> μ
    case 0x03A9: return 0x03C9;  // Ω -> ω
    default: return (wchar_t)towlower(c);
    }
}

inline std::wstring lower(std::wstring_view text) {
    std::wstring out;
    out.reserve(text.size());
    for (wchar_t c : text) out += lowerChar(c);
    return out;
}

// Trim and collapse blanks, and fold ² ³ to 2 3 as upstream's tokenizer does for unit lookup.
inline std::wstring normalizeUnit(std::wstring_view text) {
    std::wstring out;
    bool pendingSpace = false;
    for (wchar_t c : text) {
        if (calc::detail::blank(c)) {
            if (!out.empty()) pendingSpace = true;
            continue;
        }
        if (pendingSpace) out += L' ', pendingSpace = false;
        out += c == 0x00B2 ? L'2' : c == 0x00B3 ? L'3' : c;
    }
    return out;
}

inline const UnitRecord* explicitUnit(std::wstring_view name) {
    if (name.empty()) return nullptr;
    for (const UnitRecord& r : kTable)
        if (aliasMatch(r.aliases, name)) return &r;
    return nullptr;
}

inline Resolved resolveRecord(const UnitRecord& r) { return {r.symbol, r.category, r.factor, r.offset}; }

struct MetricPrefix {
    const wchar_t* key;
    const wchar_t* labelLower;
    double factor;
};

inline constexpr MetricPrefix kMetricPrefixes[] = {
    {L"p", L"pico", 1e-12}, {L"n", L"nano", 1e-9}, {L"µ", L"micro", 1e-6}, {L"m", L"milli", 1e-3},
    {L"c", L"centi", 1e-2}, {L"d", L"deci", 1e-1}, {L"k", L"kilo", 1e3},   {L"M", L"mega", 1e6},
    {L"G", L"giga", 1e9},   {L"T", L"tera", 1e12}, {L"P", L"peta", 1e15},
};

struct MetricBase {
    const wchar_t* symbol;
    const wchar_t* nounLower;
    Category category;
    double factor;
};

// Matches the kTable entries for m, g, s, hz, n, j, w and pa without scanning kTable per keystroke.
inline constexpr MetricBase kMetricBases[] = {
    {L"m", L"meters", Category::length, 1.0},        {L"g", L"grams", Category::weight, 0.001},
    {L"s", L"seconds", Category::time, 1.0},         {L"Hz", L"hertz", Category::frequency, 1.0},
    {L"N", L"newtons", Category::force, 1.0},        {L"J", L"joules", Category::energy, 1.0},
    {L"W", L"watts", Category::power, 1.0},          {L"Pa", L"pascals", Category::pressure, 1.0},
};

// The metric prefixes upstream generates from m, g, s, hz, n, j, w and pa.
inline std::optional<Resolved> metricUnit(std::wstring_view name) {
    if (name.size() < 2) return std::nullopt;
    for (const MetricPrefix& prefix : kMetricPrefixes) {
        std::wstring_view keyView(prefix.key);
        bool symPrefix = name.starts_with(keyView) ||
                         (prefix.key[0] == 0x00B5 && (name[0] == L'u' || name[0] == 0x03BC));
        if (symPrefix) {
            std::wstring_view rest = name.substr(keyView.size());
            for (const MetricBase& base : kMetricBases) {
                if (rest == base.symbol)
                    return Resolved{std::wstring(prefix.key) + base.symbol, base.category, base.factor * prefix.factor, 0};
            }
        }
        std::wstring_view labelView(prefix.labelLower);
        if (name.size() > labelView.size() && name.starts_with(labelView)) {
            std::wstring_view rest = name.substr(labelView.size());
            for (const MetricBase& base : kMetricBases) {
                std::wstring_view noun(base.nounLower);
                if (rest == noun || (noun.size() > 1 && noun.back() == L's' && rest == noun.substr(0, noun.size() - 1)))
                    return Resolved{std::wstring(prefix.key) + base.symbol, base.category, base.factor * prefix.factor, 0};
            }
        }
    }
    return std::nullopt;
}

struct DataPrefix {
    const wchar_t* key;
    const wchar_t* label;
    double factor;
};

inline constexpr DataPrefix kDataPrefixes[] = {
    {L"", L"", 1.0}, {L"k", L"Kilo", 1e3}, {L"M", L"Mega", 1e6}, {L"G", L"Giga", 1e9},
    {L"T", L"Tera", 1e12}, {L"Ki", L"Kibi", 1024.0}, {L"Mi", L"Mebi", 1048576.0},
    {L"Gi", L"Gibi", 1073741824.0}, {L"Ti", L"Tebi", 1099511627776.0},
};

// Byte and bit rates upstream's catalog adds for each data prefix.
inline std::optional<Resolved> dataUnit(std::wstring_view name) {
    if (name.ends_with(L"B/s")) {
        std::wstring_view head = name.substr(0, name.size() - 3);
        for (const DataPrefix& prefix : kDataPrefixes)
            if (head == prefix.key) return Resolved{std::wstring(name), Category::dataRate, prefix.factor, 0};
    } else if (name.ends_with(L"bit")) {
        std::wstring_view head = name.substr(0, name.size() - 3);
        if (!head.empty())
            for (const DataPrefix& prefix : kDataPrefixes)
                if (prefix.key[0] && head == prefix.key)
                    return Resolved{std::wstring(name), Category::digitalStorage, prefix.factor / 8, 0};
    } else if (name.ends_with(L"bit/s")) {
        std::wstring_view head = name.substr(0, name.size() - 5);
        if (!head.empty())
            for (const DataPrefix& prefix : kDataPrefixes)
                if (prefix.key[0] && head == prefix.key)
                    return Resolved{std::wstring(name), Category::dataRate, prefix.factor / 8, 0};
    }
    return std::nullopt;
}

inline std::optional<Resolved> lookupCombined(std::wstring_view name) {
    if (auto u = dataUnit(name)) return u;  // upstream adds these last, overwriting earlier keys
    if (const UnitRecord* r = explicitUnit(name)) return resolveRecord(*r);
    return metricUnit(name);
}

inline std::optional<Resolved> findUnit(std::wstring_view text) {
    // Avoid allocating a normalized copy when trimmed text has no collapsible blanks or superscripts.
    std::wstring_view trimmed = text;
    while (!trimmed.empty() && calc::detail::blank(trimmed.front())) trimmed.remove_prefix(1);
    while (!trimmed.empty() && calc::detail::blank(trimmed.back())) trimmed.remove_suffix(1);
    if (trimmed.empty()) return std::nullopt;
    bool needsNorm = false, needsLower = false, prevBlank = false;
    for (wchar_t c : trimmed) {
        if (calc::detail::blank(c)) {
            if (c != L' ' || prevBlank) needsNorm = true;
            prevBlank = true;
        } else {
            prevBlank = false;
            if (c == 0x00B2 || c == 0x00B3) needsNorm = true;
            if ((c >= L'A' && c <= L'Z') || c >= 0x80) needsLower = true;
        }
    }
    std::wstring owned;
    std::wstring_view normalized = trimmed;
    if (needsNorm) {
        owned = normalizeUnit(trimmed);
        if (owned.empty()) return std::nullopt;
        normalized = owned;
    }
    if (auto u = lookupCombined(normalized)) return u;
    if (!needsLower) return std::nullopt;
    std::wstring lowered = lower(normalized);
    if (lowered == normalized) return std::nullopt;
    return lookupCombined(lowered);
}

struct Dim {
    int length = 0, mass = 0, time = 0, data = 0, electricCurrent = 0, pixels = 0, substance = 0;
    constexpr bool operator==(const Dim&) const = default;
};

inline constexpr Dim categoryDim(Category c) {
    switch (c) {
    case Category::length: return {1, 0, 0, 0, 0, 0, 0};
    case Category::weight: return {0, 1, 0, 0, 0, 0, 0};
    case Category::time: return {0, 0, 1, 0, 0, 0, 0};
    case Category::area: return {2, 0, 0, 0, 0, 0, 0};
    case Category::volume: return {3, 0, 0, 0, 0, 0, 0};
    case Category::digitalStorage: return {0, 0, 0, 1, 0, 0, 0};
    case Category::speed: return {1, 0, -1, 0, 0, 0, 0};
    case Category::pressure: return {-1, 1, -2, 0, 0, 0, 0};
    case Category::dataRate: return {0, 0, -1, 1, 0, 0, 0};
    case Category::acceleration: return {1, 0, -2, 0, 0, 0, 0};
    case Category::force: return {1, 1, -2, 0, 0, 0, 0};
    case Category::energy: return {2, 1, -2, 0, 0, 0, 0};
    case Category::power: return {2, 1, -3, 0, 0, 0, 0};
    case Category::frequency: return {0, 0, -1, 0, 0, 0, 0};
    case Category::electricCurrent: return {0, 0, 0, 0, 1, 0, 0};
    case Category::voltage: return {2, 1, -3, 0, -1, 0, 0};
    case Category::resistance: return {2, 1, -3, 0, -2, 0, 0};
    case Category::electricCharge: return {0, 0, 1, 0, 1, 0, 0};
    case Category::volumeFlow: return {3, 0, -1, 0, 0, 0, 0};
    case Category::capacitance: return {-2, -1, 4, 0, 2, 0, 0};
    case Category::inductance: return {2, 1, -2, 0, -2, 0, 0};
    case Category::conductance: return {-2, -1, 3, 0, 2, 0, 0};
    case Category::magneticFlux: return {2, 1, -2, 0, -1, 0, 0};
    case Category::magneticFluxDensity: return {0, 1, -2, 0, -1, 0, 0};
    case Category::torque: return {2, 1, -2, 0, 0, 0, 0};
    case Category::substance: return {0, 0, 0, 0, 0, 0, 1};
    case Category::fuelEconomy: return {-2, 0, 0, 0, 0, 0, 0};
    case Category::fuelConsumption: return {2, 0, 0, 0, 0, 0, 0};
    case Category::pixels: return {0, 0, 0, 0, 0, 1, 0};
    case Category::pixelArea: return {0, 0, 0, 0, 0, 2, 0};
    case Category::pixelDensity: return {-1, 0, 0, 0, 0, 1, 0};
    case Category::temperature: case Category::angle: case Category::compound: return {};
    }
    return {};
}

inline constexpr bool hasDimension(Category c) {
    return c != Category::temperature && c != Category::angle && c != Category::compound;
}

inline bool compatible(Category from, Category to) {
    if (from != Category::compound && from == to) return true;
    if (!hasDimension(from) || !hasDimension(to)) return false;
    return categoryDim(from) == categoryDim(to);
}

inline bool isFuel(Category c) { return c == Category::fuelEconomy || c == Category::fuelConsumption; }

inline bool reciprocal(const Resolved& from, const Resolved& to) {
    return from.category != to.category && isFuel(from.category) && isFuel(to.category);
}

inline std::optional<calc::Result> measurement(double amount, const Resolved& unit) {
    if (!std::isfinite(amount)) return std::nullopt;
    std::wstring copy = calc::detail::copyText(amount);
    std::wstring display = calc::detail::grouped(copy) + L" " + unit.symbol;
    // CSS lengths copy unspaced, as upstream does, so the answer pastes into a stylesheet.
    std::wstring copied = copy + (unit.category == Category::pixels ? L"" : L" ") + unit.symbol;
    return calc::Result{display, copied};
}

inline std::optional<calc::Result> convert(const Resolved& from, const Resolved& to, double input) {
    double output;
    if (reciprocal(from, to)) {
        double base = input * from.factor;
        if (base == 0) return std::nullopt;
        output = 1 / base / to.factor;
    } else {
        if (!compatible(from.category, to.category)) return std::nullopt;
        output = (input * from.factor + from.offset - to.offset) / to.factor;
    }
    if (!std::isfinite(output)) return std::nullopt;
    return measurement(output, to);
}

struct Scalar {
    double value;
    int operations;
};

// Reuse calc's tokenizer and Pratt parser for the value in front of a unit.
inline std::optional<Scalar> scalar(std::wstring_view text) {
    auto tokens = calc::detail::tokenize(std::wstring(text));
    if (!tokens || tokens->empty()) return std::nullopt;
    calc::detail::Parser parser{*tokens};
    auto value = parser.expression(0);
    if (!value || parser.pos != tokens->size() || !std::isfinite(value->effective())) return std::nullopt;
    return Scalar{value->effective(), parser.operations};
}

struct SplitUnit {
    std::wstring prefix;
    std::wstring rawUnit;
    Resolved unit;
};

inline std::wstring_view trimView(std::wstring_view text) {
    while (!text.empty() && calc::detail::blank(text.front())) text.remove_prefix(1);
    while (!text.empty() && calc::detail::blank(text.back())) text.remove_suffix(1);
    return text;
}

inline bool unitStartChar(wchar_t c) { return isAsciiLetter(c) || c >= 0x80; }

inline std::optional<SplitUnit> splitTrailingUnit(std::wstring_view text, bool allowEmptyPrefix) {
    std::wstring_view s = trimView(text);
    for (size_t start = allowEmptyPrefix ? 0 : 1; start < s.size(); ++start) {
        bool boundary = start == 0 || (calc::detail::blank(s[start - 1]) && !calc::detail::blank(s[start])) ||
                        (unitStartChar(s[start]) && !calc::detail::blank(s[start]) &&
                         (calc::detail::digit(s[start - 1]) || s[start - 1] == L')'));
        if (!boundary) continue;
        std::wstring_view unitText = trimView(s.substr(start));
        if (unitText.empty()) continue;
        auto unit = findUnit(unitText);
        if (!unit) continue;
        std::wstring_view prefix = trimView(s.substr(0, start));
        if (prefix.empty()) {
            if (!allowEmptyPrefix) continue;
            return SplitUnit{L"", std::wstring(unitText), *unit};
        }
        if (!scalar(prefix)) continue;
        return SplitUnit{std::wstring(prefix), std::wstring(unitText), *unit};
    }
    return std::nullopt;
}

inline bool connectorWord(std::wstring_view s, size_t at, std::wstring_view word) {
    if (at + word.size() > s.size()) return false;
    if (at > 0 && unitStartChar(s[at - 1])) return false;
    if (at + word.size() < s.size() && unitStartChar(s[at + word.size()])) return false;
    for (size_t i = 0; i < word.size(); ++i)
        if (lowerChar(s[at + i]) != word[i]) return false;
    return true;
}

// `expr unit (to|in|as|->|→) unit`, scanning connectors from the right so `10 in in cm` works.
inline std::optional<calc::Result> explicitConversion(std::wstring_view query) {
    std::wstring_view s = trimView(query);
    for (size_t at = s.size(); at > 0; --at) {
        size_t pos = 0, len = 0;
        if (s[at - 1] == 0x2192) {  // →
            pos = at - 1, len = 1;
        } else if (at >= 2 && s[at - 2] == L'-' && s[at - 1] == L'>') {
            pos = at - 2, len = 2;
        } else if (connectorWord(s, at - 1, L"to")) {
            pos = at - 1, len = 2;
        } else if (connectorWord(s, at - 1, L"in")) {
            pos = at - 1, len = 2;
        } else if (connectorWord(s, at - 1, L"as")) {
            pos = at - 1, len = 2;
        } else {
            continue;
        }
        auto to = findUnit(trimView(s.substr(pos + len)));
        if (!to) continue;
        auto from = splitTrailingUnit(s.substr(0, pos), true);
        if (!from) continue;
        double input = 1;
        if (!from->prefix.empty()) {
            auto value = scalar(from->prefix);
            if (!value) continue;
            input = value->value;
        }
        if (auto result = convert(from->unit, *to, input)) return result;
    }
    return std::nullopt;
}

inline std::optional<calc::Result> bareConversion(std::wstring_view query) {
    auto split = splitTrailingUnit(query, false);
    if (!split) return std::nullopt;
    // A spaced `k` stays an app search, as upstream keeps Kelvin for a conversion target instead.
    if (lower(normalizeUnit(split->rawUnit)) == L"k") return std::nullopt;
    auto value = scalar(split->prefix);
    if (!value) return std::nullopt;
    if (value->operations > 0) return measurement(value->value, split->unit);  // typed units are kept
    for (const AutoTarget& target : kAutoTargets) {
        if (split->unit.symbol != target.from) continue;
        auto to = findUnit(target.to);
        if (!to) return std::nullopt;
        if (target.compound) {
            double feet = (value->value * split->unit.factor + split->unit.offset - to->offset) / to->factor;
            if (!std::isfinite(feet)) return std::nullopt;
            std::wstring sign = feet < 0 ? L"-" : L"";
            double magnitude = std::fabs(feet), wholeFeet = std::trunc(magnitude);
            double inches = (magnitude - wholeFeet) * 12;
            std::wstring feetPart;
            if (wholeFeet != 0) {
                std::wstring whole = calc::detail::copyText(wholeFeet);
                feetPart = sign + calc::detail::grouped(whole) + L" " + (wholeFeet == 1 ? L"foot" : L"feet");
            }
            std::wstring inchText = calc::detail::grouped(calc::detail::copyText(inches));
            std::wstring inchPart = inchText + L" " + (inchText == L"1" ? L"inch" : L"inches");
            std::wstring text = feetPart.empty() ? sign + inchPart : feetPart + L" " + inchPart;
            return calc::Result{text, text};
        }
        return convert(split->unit, *to, value->value);
    }
    return std::nullopt;
}

// `day s` -> `1 day` in `s`, same category only, so two-word app searches don't answer.
inline std::optional<calc::Result> pairConversion(std::wstring_view query) {
    std::wstring_view s = trimView(query);
    for (size_t i = 0; i < s.size(); ++i) {
        if (!calc::detail::blank(s[i])) continue;
        std::wstring_view left = trimView(s.substr(0, i)), right = trimView(s.substr(i));
        if (left.empty() || right.empty()) continue;
        auto from = findUnit(left), to = findUnit(right);
        if (!from || !to || from->category != to->category) continue;
        if (auto result = convert(*from, *to, 1)) return result;
    }
    return std::nullopt;
}

}  // namespace detail

// The answer to a unit query; nil for anything that is not one, including mismatched units and plain arithmetic.
inline std::optional<calc::Result> evaluate(const std::wstring& query) {
    if (query.size() > 256) return std::nullopt;
    std::wstring_view s = detail::trimView(query);
    if (s.empty()) return std::nullopt;
    if (auto result = detail::explicitConversion(s)) return result;
    if (auto result = detail::bareConversion(s)) return result;
    return detail::pairConversion(s);
}

}  // namespace units
