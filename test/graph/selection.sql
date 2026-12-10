SET threads=1;
SET disabled_optimizers='compressed_materialization';
CREATE TEMP TABLE graph_t(a BIGINT,b BIGINT,id INTEGER);
INSERT INTO graph_t VALUES (1,10,1),(1,20,2),(2,10,3),(3,30,4),(3,30,5),(NULL,10,6),(1,NULL,7),(-2147483649,9223372036854775807,8),(1,30,9),(3,10,10);
CREATE TEMP TABLE graph_s(a BIGINT,b BIGINT,tag INTEGER);
INSERT INTO graph_s VALUES (1,10,1),(1,10,2),(3,30,3),(NULL,10,4),(1,NULL,5);
SET root_graph_selection=true;
EXPLAIN ANALYZE SELECT t.* FROM graph_t t SEMI JOIN graph_s s USING(a,b);
EXPLAIN ANALYZE SELECT t.* FROM graph_t t SEMI JOIN graph_s s ON t.a IS NOT DISTINCT FROM s.a AND t.b IS NOT DISTINCT FROM s.b;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT * FROM graph_t WHERE a=1;
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT * FROM graph_t WHERE a=1;
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: scalar_eq') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT * FROM graph_t WHERE a IN (1,3);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT * FROM graph_t WHERE a IN (1,3);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: literal_in') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT * FROM graph_t WHERE a BETWEEN 1 AND 3;
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT * FROM graph_t WHERE a BETWEEN 1 AND 3;
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: between') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT * FROM graph_t WHERE a IN (SELECT a FROM graph_s);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT * FROM graph_t WHERE a IN (SELECT a FROM graph_s);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: subquery_in') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM graph_t t WHERE EXISTS (SELECT 1 FROM graph_s s WHERE t.a=s.a AND t.b=s.b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM graph_t t WHERE EXISTS (SELECT 1 FROM graph_s s WHERE t.a=s.a AND t.b=s.b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: exists') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM graph_t t SEMI JOIN graph_s s USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM graph_t t SEMI JOIN graph_s s USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: semi') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.*,s.tag FROM graph_t t JOIN graph_s s ON t.a=s.a AND t.b=s.b;
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.*,s.tag FROM graph_t t JOIN graph_s s ON t.a=s.a AND t.b=s.b;
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: inner_on') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.*,s.tag FROM graph_t t JOIN graph_s s USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.*,s.tag FROM graph_t t JOIN graph_s s USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: using') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM graph_t t SEMI JOIN graph_s s ON t.b=s.b AND t.a=s.a;
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM graph_t t SEMI JOIN graph_s s ON t.b=s.b AND t.a=s.a;
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: permuted_keys') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT * FROM graph_t WHERE ROW(a,b) IN (SELECT ROW(a,b) FROM graph_s);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT * FROM graph_t WHERE ROW(a,b) IN (SELECT ROW(a,b) FROM graph_s);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: row_in') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT * FROM graph_t WHERE ROW(a,b) IN (ROW(1,10),ROW(3,30));
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT * FROM graph_t WHERE ROW(a,b) IN (ROW(1,10),ROW(3,30));
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: row_literal_in') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM graph_t t ANTI JOIN graph_s s USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM graph_t t ANTI JOIN graph_s s USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: anti') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM graph_t t WHERE NOT EXISTS (SELECT 1 FROM graph_s s WHERE t.a=s.a AND t.b=s.b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM graph_t t WHERE NOT EXISTS (SELECT 1 FROM graph_s s WHERE t.a=s.a AND t.b=s.b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: not_exists') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT * FROM graph_t WHERE a NOT IN (SELECT a FROM graph_s);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT * FROM graph_t WHERE a NOT IN (SELECT a FROM graph_s);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: not_in') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT * FROM graph_t WHERE a=1 AND b=10;
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT * FROM graph_t WHERE a=1 AND b=10;
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: and') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT * FROM graph_t WHERE (a=1 AND b=10) OR (a=3 AND b=30);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT * FROM graph_t WHERE (a=1 AND b=10) OR (a=3 AND b=30);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: or') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS WITH s AS (SELECT a,b FROM graph_s WHERE tag<4) SELECT t.* FROM graph_t t SEMI JOIN s USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS WITH s AS (SELECT a,b FROM graph_s WHERE tag<4) SELECT t.* FROM graph_t t SEMI JOIN s USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: cte') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS WITH s AS MATERIALIZED (SELECT a,b FROM graph_s WHERE tag<4) SELECT t.* FROM graph_t t SEMI JOIN s USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS WITH s AS MATERIALIZED (SELECT a,b FROM graph_s WHERE tag<4) SELECT t.* FROM graph_t t SEMI JOIN s USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: materialized_cte') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM graph_t t SEMI JOIN (SELECT a,min(b) AS b FROM graph_s GROUP BY a) s USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM graph_t t SEMI JOIN (SELECT a,min(b) AS b FROM graph_s GROUP BY a) s USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: aggregate') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM graph_t t SEMI JOIN (SELECT a,abs(b) AS b FROM graph_s) s USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM graph_t t SEMI JOIN (SELECT a,abs(b) AS b FROM graph_s) s USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: function') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM graph_t t SEMI JOIN graph_s s ON t.a::HUGEINT=s.a::HUGEINT AND t.b=s.b;
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM graph_t t SEMI JOIN graph_s s ON t.a::HUGEINT=s.a::HUGEINT AND t.b=s.b;
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: cast') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM graph_t t SEMI JOIN graph_s s ON t.a+1=s.a AND t.b=s.b;
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM graph_t t SEMI JOIN graph_s s ON t.a+1=s.a AND t.b=s.b;
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: arithmetic') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.*,s.tag FROM graph_t t LEFT JOIN graph_s s USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.*,s.tag FROM graph_t t LEFT JOIN graph_s s USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: left') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.*,s.tag FROM graph_t t RIGHT JOIN graph_s s USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.*,s.tag FROM graph_t t RIGHT JOIN graph_s s USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: right') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.*,s.tag FROM graph_t t FULL JOIN graph_s s USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.*,s.tag FROM graph_t t FULL JOIN graph_s s USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: full') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT a,b,a IN (SELECT a FROM graph_s) AS found FROM graph_t;
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT a,b,a IN (SELECT a FROM graph_s) AS found FROM graph_t;
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: mark') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM (SELECT * FROM graph_t ORDER BY id LIMIT 3) t SEMI JOIN graph_s s USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM (SELECT * FROM graph_t ORDER BY id LIMIT 3) t SEMI JOIN graph_s s USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: limit') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM (SELECT * FROM graph_t USING SAMPLE reservoir(3 ROWS) REPEATABLE(42)) t SEMI JOIN graph_s s USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM (SELECT * FROM graph_t USING SAMPLE reservoir(3 ROWS) REPEATABLE(42)) t SEMI JOIN graph_s s USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: sample') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM (SELECT *,row_number() OVER (ORDER BY id) AS n FROM graph_t) t SEMI JOIN graph_s s USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM (SELECT *,row_number() OVER (ORDER BY id) AS n FROM graph_t) t SEMI JOIN graph_s s USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: window') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM graph_t t SEMI JOIN graph_s s ON t.a IS NOT DISTINCT FROM s.a AND t.b IS NOT DISTINCT FROM s.b;
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM graph_t t SEMI JOIN graph_s s ON t.a IS NOT DISTINCT FROM s.a AND t.b IS NOT DISTINCT FROM s.b;
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: null_safe') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM graph_t t SEMI JOIN (SELECT * FROM graph_s WHERE false) s USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM graph_t t SEMI JOIN (SELECT * FROM graph_s WHERE false) s USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: empty') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM (SELECT a AS x,b AS y,id FROM graph_t) t SEMI JOIN graph_s s ON t.x=s.a AND t.y=s.b;
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM (SELECT a AS x,b AS y,id FROM graph_t) t SEMI JOIN graph_s s ON t.x=s.a AND t.y=s.b;
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: alias') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=false;
CREATE TEMP TABLE graph_expected AS SELECT t.* FROM graph_t t SEMI JOIN (SELECT a,b FROM graph_s CROSS JOIN range(150)) s USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_actual AS SELECT t.* FROM graph_t t SEMI JOIN (SELECT a,b FROM graph_s CROSS JOIN range(150)) s USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_expected EXCEPT ALL SELECT * FROM graph_actual) AND NOT EXISTS (SELECT * FROM graph_actual EXCEPT ALL SELECT * FROM graph_expected) THEN true ELSE error('graph selection: budget') END;
DROP TABLE graph_expected;
DROP TABLE graph_actual;

SET root_graph_selection=true;
CREATE TEMP TABLE graph_expect(ids INTEGER[]);
INSERT INTO graph_expect VALUES ([1,4,5]);
PREPARE graph_repeat AS SELECT CASE WHEN (SELECT list(id ORDER BY id) FROM graph_t SEMI JOIN graph_s USING(a,b))=(SELECT ids FROM graph_expect) THEN true ELSE error('graph selection: prepared execution') END;
EXECUTE graph_repeat;
DELETE FROM graph_s;
INSERT INTO graph_s VALUES (2,10,1);
UPDATE graph_expect SET ids=[3];
EXECUTE graph_repeat;
DEALLOCATE graph_repeat;
SELECT CASE WHEN (SELECT list(id ORDER BY id) FROM graph_t SEMI JOIN graph_s USING(a,b))=[3] THEN true ELSE error('graph selection: changed keys') END;
SET disabled_optimizers='';
SET root_graph_selection=false;

SET root_graph_selection=true;
SET threads=4;
SET disabled_optimizers='compressed_materialization';
CREATE TEMP TABLE graph_many AS SELECT i%2000 AS a,i//2000 AS b FROM range(100000) r(i);
CREATE TEMP TABLE graph_many_keys AS SELECT i AS a,i%50 AS b FROM range(2000) r(i);
SET root_graph_selection=false;
CREATE TEMP TABLE graph_many_expected AS SELECT t.* FROM graph_many t SEMI JOIN graph_many_keys k USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_many_actual AS SELECT t.* FROM graph_many t SEMI JOIN graph_many_keys k USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_many_expected EXCEPT ALL SELECT * FROM graph_many_actual) AND NOT EXISTS (SELECT * FROM graph_many_actual EXCEPT ALL SELECT * FROM graph_many_expected) THEN true ELSE error('graph selection: large key set') END;
SELECT 'GRAPH_PROFILE_LARGE' AS marker;
EXPLAIN ANALYZE SELECT t.* FROM graph_many t SEMI JOIN graph_many_keys k USING(a,b);
SELECT 'GRAPH_PROFILE_LARGE_END' AS marker;
SET root_graph_selection_budget_bytes=1;
SELECT 'GRAPH_PROFILE_BUDGET' AS marker;
EXPLAIN ANALYZE SELECT t.* FROM graph_many t SEMI JOIN graph_many_keys k USING(a,b);
SELECT 'GRAPH_PROFILE_BUDGET_END' AS marker;
SELECT CASE WHEN (SELECT count(*) FROM graph_many t SEMI JOIN graph_many_keys k USING(a,b))=2000 THEN true ELSE error('graph selection: memory fallback') END;
SET root_graph_selection_budget_bytes=67108864;
SET disabled_optimizers='';
SELECT CASE WHEN (SELECT count(*) FROM graph_many t SEMI JOIN graph_many_keys k USING(a,b))=2000 THEN true ELSE error('graph selection: default optimizer') END;
SELECT 'GRAPH_PROFILE_DEFAULT' AS marker;
EXPLAIN ANALYZE SELECT t.* FROM graph_many t SEMI JOIN graph_many_keys k USING(a,b);
SELECT 'GRAPH_PROFILE_DEFAULT_END' AS marker;
SET root_graph_selection=false;
SET threads=1;

SET root_graph_selection=true;
CREATE TEMP TABLE graph_offset AS SELECT 1000000000000+i AS a,2000000000000+i%17 AS b FROM range(100000) r(i);
CREATE TEMP TABLE graph_offset_keys AS SELECT * FROM graph_offset WHERE a<1000000000032;
SET root_graph_selection=false;
CREATE TEMP TABLE graph_offset_expected AS SELECT t.* FROM graph_offset t SEMI JOIN graph_offset_keys k USING(a,b);
SET root_graph_selection=true;
CREATE TEMP TABLE graph_offset_actual AS SELECT t.* FROM graph_offset t SEMI JOIN graph_offset_keys k USING(a,b);
SELECT CASE WHEN NOT EXISTS (SELECT * FROM graph_offset_expected EXCEPT ALL SELECT * FROM graph_offset_actual) AND NOT EXISTS (SELECT * FROM graph_offset_actual EXCEPT ALL SELECT * FROM graph_offset_expected) THEN true ELSE error('graph selection: compressed offset') END;
SELECT 'GRAPH_PROFILE_OFFSET' AS marker;
EXPLAIN ANALYZE SELECT t.* FROM graph_offset t SEMI JOIN graph_offset_keys k USING(a,b);
SELECT 'GRAPH_PROFILE_OFFSET_END' AS marker;
SET root_graph_selection=false;
