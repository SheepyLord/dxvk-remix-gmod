# Enhanced sky options

Game integrations select the Enhanced sky through `SetConfigVariable("rtx.skyMode", "2")`. Mode 0 renders the
game's sky and mode 1 renders the Standard atmosphere. A live VR session interprets 2 as 1 on the device,
including its desktop view. Ending the session makes the requested Enhanced sky available again.

All 221 live library settings use `rtx.atmosphere.numos.` followed by the library suffix. For example,
`rtx.atmosphere.numos.cloudDensity` defaults to 20 per kilometre, and `rtx.atmosphere.numos.moon2.phase`
addresses the third configurable moon. Quality levels 0, 1 and 2 select High, Medium and Low.
The Enhanced mist policy below controls how the two fog renderers share the view.

| Additional option below `rtx.atmosphere.numos.` | Use |
|---|---|
| `nightSkyImage` | True by default. Show the Night sky editor's four image layers. False selects the physical NUMOS stars and Milky Way. |
| `groundColor` | 0.16, 0.21, 0.28 by default, a pale blue-grey close to the sky near the horizon. The linear albedo per channel of the plain below the horizon (No horizon off). The library's grey `groundAlbedo` still sets the light the ground returns to the air and to cloud bases. |
| `worldChangeCount` | Change the counter when the map or world changes to invalidate ground measurements. |
| `cloudMotionVectors` | Use the cloud's depth and motion where it covers a surface. |
| `cloudMotionVectorCoverage` | Opacity threshold for choosing the cloud depth. |
| `weather.preset` | Manual built-in name. An empty name uses the current numeric sky settings. |
| `weather.followGame` | Allow a recognized game weather to take priority over the manual preset. |
| `weather.gameWeather` | First built-in name recognized in the comma-separated list. Names are case-insensitive. |
| `weather.gameWeatherOutgoing` | Outgoing game's weather for an explicitly controlled blend. |
| `weather.gameWeatherBlend` | Blend from outgoing to incoming over 0–1. A negative value uses the timed transition. |
| `weather.transitionSeconds` | Duration of automatic transitions. Zero switches immediately. |

Built-in names are `Clear`, `Fair`, `PartlyCloudy`, `Cloudy`, `Overcast`, `Haze`, `Fog`, `Storm`, `Drizzle`,
`Altostratus` and `Cirrus`. A preset supplies the fields the library defines for that weather. Other fields
come from the current numeric settings. For fully custom weather, clear `weather.preset` and `weather.gameWeather`
and set the numeric fields. All selection and blending take place in memory.

[RtxOptions.md](../RtxOptions.md) lists every key, type, default and limit.
[NumosSky.md](../documentation/NumosSky.md) describes rendering and the files to ship.

## Sun rays

The `rays.` options control a camera-only pass over the sun's single scattering beyond the near haze.
`enable` and `strength` switch it or scale the removed sunlight. `quality` follows sky quality at -1.
`rangeKm`, `steps` and `historyWeight` control its reach, sampling and temporal filter.
A shared gain caps the loss at two stops in every sky channel. The march uses the renderer's spatiotemporal
blue noise and filters reprojected history on the ray grid. Its correction stops at the NUMOS planet limb.
`debugView` shows removed light (1), the unshadowed integral (2), shadowed distance fraction (3),
or start and end in red and green on a logarithmic distance scale (4).

## Enhanced mist

`rtx.atmosphere.numos.volumetrics` defaults to 0, which pauses Remix's froxel passes. Value 1 hands off from
the player's Remix fog to NUMOS air at the camera froxel range. Value 2 restores the original exclusive
selection by `rtx.volumetrics.enable`. The device reads the player's setting at frame begin and resets
fog histories across a policy change. VR uses the Standard sky policy.

## Rainbow

`rainbow.strength` (0–4, default 0) sets the rain contribution. `rainbow.distanceMeters` (120) and
`rainbow.depthMeters` (600) describe the start and thickness of the sunlit rain in haze metres.
The primary and secondary are centred on the antisolar direction. Ground sunlight supplies their colour.
Cloud and near-haze visibility are sampled along the part of the curtain in front of the camera surface.

## Editing a live sky

The host applies `rtx.atmosphere.numos.nightSkyImage` to NUMOS's effective `nightSkyStars` setting
at frame start. The existing Stars and Milky Way checkbox in Alt+X edits that same source choice.
The image and shooting stars get six stops above the physical Milky Way calibration. The real stars
use its original light units. `rtx.atmosphere.eclipseEnable` and `rtx.atmosphere.eclipseTotalityLight`
also govern the Enhanced sky's sunlight and its light on clouds and surfaces.

In the Alt+X developer menu, Game Setup → Step 2: Parameter Tuning → Sky Tuning uses the same `rtx.skyMode` option as the API.
Enhanced adds six tabs and a built-in weather selector. Graphics Settings exposes the night, haze and
cloud controls. These widgets set the live option layer used by `SetConfigVariable`. A later companion
write takes effect there too. The preset window shows the game's incoming and outgoing weather and blend.
Recognized built-in names use the menu language. Other game identifiers are shown verbatim.
