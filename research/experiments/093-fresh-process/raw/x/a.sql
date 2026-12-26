ATTACH '~/autoresearch/queue-2026-12-23/traces-sf10/tpch.duckdb' AS tpch (READ_ONLY);
SET threads = 1;
.timer off
SET unchained_join = true;
.output
.print @dense_orders_three_columns,true,0
.output /dev/null
.timer on
SELECT sum(l_extendedprice), sum(o_totalprice), sum(o_custkey), sum(o_shippriority) FROM tpch.lineitem JOIN tpch.orders ON l_orderkey = o_orderkey;
.timer off
.output
.timer off
SET unchained_join = false;
.output
.print @dense_orders_three_columns,false,0
.output /dev/null
.timer on
SELECT sum(l_extendedprice), sum(o_totalprice), sum(o_custkey), sum(o_shippriority) FROM tpch.lineitem JOIN tpch.orders ON l_orderkey = o_orderkey;
.timer off
.output
.timer off
SET unchained_join = true;
.output
.print @dense_orders_three_columns,true,1
.output /dev/null
.timer on
SELECT sum(l_extendedprice), sum(o_totalprice), sum(o_custkey), sum(o_shippriority) FROM tpch.lineitem JOIN tpch.orders ON l_orderkey = o_orderkey;
.timer off
.output
.timer off
SET unchained_join = false;
.output
.print @dense_orders_three_columns,false,1
.output /dev/null
.timer on
SELECT sum(l_extendedprice), sum(o_totalprice), sum(o_custkey), sum(o_shippriority) FROM tpch.lineitem JOIN tpch.orders ON l_orderkey = o_orderkey;
.timer off
.output
.timer off
SET unchained_join = true;
.output
.print @dense_orders_three_columns,true,2
.output /dev/null
.timer on
SELECT sum(l_extendedprice), sum(o_totalprice), sum(o_custkey), sum(o_shippriority) FROM tpch.lineitem JOIN tpch.orders ON l_orderkey = o_orderkey;
.timer off
.output
.timer off
SET unchained_join = false;
.output
.print @dense_orders_three_columns,false,2
.output /dev/null
.timer on
SELECT sum(l_extendedprice), sum(o_totalprice), sum(o_custkey), sum(o_shippriority) FROM tpch.lineitem JOIN tpch.orders ON l_orderkey = o_orderkey;
.timer off
.output
.timer off
SET unchained_join = true;
.output
.print @dense_orders_three_columns,true,3
.output /dev/null
.timer on
SELECT sum(l_extendedprice), sum(o_totalprice), sum(o_custkey), sum(o_shippriority) FROM tpch.lineitem JOIN tpch.orders ON l_orderkey = o_orderkey;
.timer off
.output
.timer off
SET unchained_join = false;
.output
.print @dense_orders_three_columns,false,3
.output /dev/null
.timer on
SELECT sum(l_extendedprice), sum(o_totalprice), sum(o_custkey), sum(o_shippriority) FROM tpch.lineitem JOIN tpch.orders ON l_orderkey = o_orderkey;
.timer off
.output
.timer off
SET unchained_join = true;
.output
.print @dense_orders_three_columns,true,4
.output /dev/null
.timer on
SELECT sum(l_extendedprice), sum(o_totalprice), sum(o_custkey), sum(o_shippriority) FROM tpch.lineitem JOIN tpch.orders ON l_orderkey = o_orderkey;
.timer off
.output
.timer off
SET unchained_join = false;
.output
.print @dense_orders_three_columns,false,4
.output /dev/null
.timer on
SELECT sum(l_extendedprice), sum(o_totalprice), sum(o_custkey), sum(o_shippriority) FROM tpch.lineitem JOIN tpch.orders ON l_orderkey = o_orderkey;
.timer off
.output
.timer off
SET unchained_join = true;
.output
.print @dense_orders_three_columns,true,5
.output /dev/null
.timer on
SELECT sum(l_extendedprice), sum(o_totalprice), sum(o_custkey), sum(o_shippriority) FROM tpch.lineitem JOIN tpch.orders ON l_orderkey = o_orderkey;
.timer off
.output
.timer off
SET unchained_join = false;
.output
.print @dense_orders_three_columns,false,5
.output /dev/null
.timer on
SELECT sum(l_extendedprice), sum(o_totalprice), sum(o_custkey), sum(o_shippriority) FROM tpch.lineitem JOIN tpch.orders ON l_orderkey = o_orderkey;
.timer off
.output
