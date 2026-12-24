#!/bin/sh
export PATH=/proc/boot:$PATH
for P in $(pidin ar | awk '$2 ~ /brochure/ {print $1}'); do
  role=$(pidin ar | awk -v p="$P" '$1 == p {print $2}' | sed 's|.*/||')
  echo "=== $P $role"
  awk -F, 'NR>1 {
      name=$15
      for (i=16;i<=NF;i++) name=name "," $i
      tot[name]++
      if ($8 != "0xffffffffffffffff") res[name]++
      else nonres[name]++
    }
    END {
      for (k in tot) printf "%6d %6d %6d %s\n", tot[k], res[k]+0, nonres[k]+0, k
    }' /proc/$P/mappings 2>/dev/null
  echo "===END"
done
