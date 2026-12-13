-- Review candidates for #2417 on a copy of a schema 56+ shots.db.
-- sqlite3 -readonly -header -column shots.db < tools/shot_bean_history.sql
-- A matching recipe title is a clue only. A bag may have been renamed or
-- reused deliberately. Compare each shot with its own Visualizer record.
-- Recipes are live, so a later recipe rename can also hide a match.
-- UTC avoids silently applying the investigating computer's time zone.
WITH history AS (
    SELECT s.id AS shot_id, datetime(s.timestamp, 'unixepoch') AS shot_utc,
           s.visualizer_id, s.recipe_id, r.name AS recipe,
           v.bag_id, s.bean_values_id, b.current_values_id,
           trim(coalesce(trim(v.roaster_name), '') || ' ' ||
                coalesce(trim(v.coffee_name), '')) AS recorded,
           v.coffee_name AS recorded_coffee, v.roast_date AS recorded_roast,
           trim(coalesce(trim(c.roaster_name), '') || ' ' ||
                coalesce(trim(c.coffee_name), '')) AS current_label,
           c.roast_date AS current_roast, b.visualizer_bag_id AS local_bag_link,
           -- VisualizerSync::Field: brand, type, roast date/level, canonical and bag
           (s.visualizer_dirty & 81935) <> 0 AS pending_bean_edit
    FROM shots s
    JOIN recipes r ON r.id = s.recipe_id
    JOIN bean_values v ON v.id = s.bean_values_id
    JOIN coffee_bags b ON b.id = v.bag_id
    JOIN bean_values c ON c.id = b.current_values_id AND c.bag_id = b.id
)
SELECT * FROM history
WHERE trim(recipe) <> ''
  AND (trim(recipe) = recorded COLLATE NOCASE
       OR trim(recipe) = trim(recorded_coffee) COLLATE NOCASE)
  AND recorded <> current_label COLLATE NOCASE
ORDER BY bag_id, shot_utc, shot_id;
