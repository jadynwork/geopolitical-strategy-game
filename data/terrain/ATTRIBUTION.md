# Terrain data sources and licences

All inputs are open data that allow use in a commercial game with attribution
where stated. No third-party code is shipped; the tools in `tools/` only
convert data.

| Data | Source | Licence / terms | Attribution |
| --- | --- | --- | --- |
| Global land colour | Natural Earth I with land cover (`NE1_HR_LC`), naturalearthdata.com (served from `naturalearth.s3.amazonaws.com`) | Public domain | Natural Earth (optional, given) |
| Colour grading table and theater imagery | Copernicus Sentinel-2 Level-2A true colour (`TCI`), AWS Open Data `sentinel-cogs` bucket | Copernicus Sentinel data legal notice: free, full and open use, including commercial, with attribution | "Contains modified Copernicus Sentinel data 2023-2024" |
| Map features for sector maps (rivers, roads, railways, lakes, urban areas, airports, towns): `world/features.bin` | Natural Earth 1:10m vectors (`ne_10m_rivers_lake_centerlines`, `ne_10m_roads`, `ne_10m_lakes`, `ne_10m_urban_areas`, `ne_10m_airports`, `ne_10m_populated_places_simple`, `ne_10m_railroads`, `ne_10m_rivers_europe`, `ne_10m_rivers_north_america`), via github.com/nvkelso/natural-earth-vector | Public domain | Natural Earth (optional, given) |
| Elevation and sea depth | AWS Terrain Tiles (Terrarium), `elevation-tiles-prod`, compiled from SRTM, GMTED2010, ETOPO1, NED, and other open sources | Open data; per-source terms listed at github.com/tilezen/joerd/blob/master/docs/attribution.md | See below |

Terrain Tiles attribution (as requested by the dataset):

> ArcticDEM terrain data DEM(s) were created from DigitalGlobe, Inc., imagery and
> funded under National Science Foundation awards 1043681, 1559691, and 1542736;
> Australia terrain data © Commonwealth of Australia (Geoscience Australia) 2017;
> Austria terrain data © offene Daten Österreichs – Digitales Geländemodell (DGM)
> Österreich; Canada terrain data contains information licensed under the Open
> Government Licence – Canada; Europe terrain data produced using Copernicus data
> and information funded by the European Union - EU-DEM layers; Global
> ETOPO1 terrain data U.S. National Oceanic and Atmospheric Administration;
> Mexico terrain data source: INEGI, Continental relief, 2016; New Zealand
> terrain data Copyright 2011 Crown copyright (c) Land Information New Zealand
> and the New Zealand Government (All rights reserved); Norway terrain data © Kartverket;
> United Kingdom terrain data © Environment Agency copyright and/or database
> right 2015. All rights reserved; United States 3DEP (formerly NED) and global
> GMTED2010 and SRTM terrain data courtesy of the U.S. Geological Survey.

The in-game credits screen should carry the Sentinel-2 and Terrain Tiles lines.
