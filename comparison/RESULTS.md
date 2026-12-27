# Results

Median time per iteration in nanoseconds, lower is better. Five repetitions,
pinned to one core of an AMD Ryzen 7 5700U (governor `performance`), Linux,
Release builds, Lua 5.4.9. `–`: skipped by that library's own benchmark.

The spread between repetitions is below 5 % for most scenarios and up to 13 %
for a few; treat differences of that size as a tie. Library versions, variants
and what each scenario does: [README.md](README.md).

## GCC 15.2.0

| scenario | LuaEmbed | sol2 | sol2 safe | LuaBridge3 | LuaBridge3 strict | LuaBridge |
|---|---:|---:|---:|---:|---:|---:|
| table_global_string_get | 19 | 12 | 16 | 86 | 85 | 76 |
| table_global_string_set | 20 | 11 | 12 | 13 | 14 | 10 |
| table_get | 27 | 18 | 30 | 103 | 107 | 128 |
| table_set | 37 | 17 | 25 | 87 | 90 | 120 |
| table_chained_get | 37 | 30 | 34 | 124 | 124 | 350 |
| table_chained_set | 41 | 30 | 32 | 111 | 115 | 339 |
| c_function | 73 | 136 | 271 | 69 | 69 | 59 |
| c_function_through_lua_in_c | 65 | 33 | 68 | 67 | 69 | 88 |
| lua_function_in_c | 54 | 19 | 51 | 49 | 51 | 76 |
| member_function_call | 190 | 371 | 670 | 275 | 277 | 259 |
| userdata_variable_access | 316 | 297 | 587 | 400 | 379 | 478 |
| userdata_variable_access_large | 324 | 322 | 618 | 388 | 363 | – |
| userdata_variable_access_last | 317 | 317 | 624 | 392 | 378 | – |
| multi_return_lua | 76 | 145 | 279 | 80 | 74 | 60 |
| multi_return | 76 | 37 | 93 | 78 | 75 | – |
| stateful_function_object | 69 | 31 | 71 | 68 | 66 | – |
| derived_base | 428 | 599 | 1329 | 1218 | 1201 | – |
| return_userdata | 204 | 243 | 386 | 278 | 271 | 253 |
| optional_success | 31 | 42 | 42 | 31 | 31 | 252 |
| optional_half_failure | 26 | 29 | 28 | 23 | 23 | 240 |
| optional_failure | 17 | 14 | 15 | 16 | 15 | 28 |
| implicit_inheritance | 122 | 177 | 317 | 232 | 231 | – |
| userdata_variable_write | 120 | 161 | 342 | 140 | 134 | 167 |
| userdata_property_getter | 127 | 162 | 361 | 170 | 162 | 181 |
| userdata_property_setter | 124 | 165 | 341 | 162 | 156 | 171 |
| lambda_capture | 81 | 140 | 274 | 76 | 76 | 62 |
| shared_ptr_return | 187 | 295 | 570 | 357 | 346 | – |
| shared_ptr_pass | 147 | 137 | 276 | 105 | 104 | – |
| static_member_function_call | 93 | 252 | 443 | 149 | 148 | 111 |
| derived_method_call | 126 | 241 | 528 | 200 | 190 | 149 |

## Clang 21.1.8

| scenario | LuaEmbed | sol2 | sol2 safe | LuaBridge3 | LuaBridge3 strict | LuaBridge |
|---|---:|---:|---:|---:|---:|---:|
| table_global_string_get | 19 | 12 | 16 | 75 | 76 | 82 |
| table_global_string_set | 24 | 11 | 14 | 12 | 12 | 10 |
| table_get | 34 | 19 | 28 | 110 | 116 | 107 |
| table_set | 44 | 16 | 28 | 95 | 96 | 98 |
| table_chained_get | 49 | 38 | 31 | 122 | 128 | 286 |
| table_chained_set | 51 | 31 | 35 | 107 | 107 | 284 |
| c_function | 73 | 127 | 257 | 77 | 74 | 60 |
| c_function_through_lua_in_c | 69 | 35 | 69 | 73 | 72 | 80 |
| lua_function_in_c | 58 | 25 | 52 | 47 | 47 | 68 |
| member_function_call | 202 | 374 | 661 | 313 | 308 | 291 |
| userdata_variable_access | 344 | 294 | 585 | 410 | 405 | 521 |
| userdata_variable_access_large | 345 | 325 | 617 | 412 | 407 | – |
| userdata_variable_access_last | 344 | 325 | 619 | 399 | 405 | – |
| multi_return_lua | 81 | 129 | 265 | 89 | 89 | 57 |
| multi_return | 83 | 38 | 90 | 83 | 82 | – |
| stateful_function_object | 73 | 35 | 66 | 71 | 69 | – |
| derived_base | 448 | 618 | 1459 | 1190 | 1195 | – |
| return_userdata | 215 | 239 | 383 | 287 | 286 | 257 |
| optional_success | 40 | 37 | 33 | 34 | 36 | 202 |
| optional_half_failure | 35 | 31 | 29 | 29 | 29 | 192 |
| optional_failure | 25 | 16 | 16 | 19 | 20 | 33 |
| implicit_inheritance | 118 | 168 | 299 | 229 | 231 | – |
| userdata_variable_write | 130 | 156 | 340 | 152 | 151 | 186 |
| userdata_property_getter | 141 | 160 | 355 | 183 | 188 | 199 |
| userdata_property_setter | 133 | 157 | 348 | 179 | 176 | 185 |
| lambda_capture | 75 | 123 | 260 | 75 | 74 | 64 |
| shared_ptr_return | 188 | 300 | 544 | 372 | 378 | – |
| shared_ptr_pass | 157 | 134 | 263 | 120 | 116 | – |
| static_member_function_call | 83 | 247 | 410 | 164 | 162 | 118 |
| derived_method_call | 126 | 248 | 515 | 203 | 203 | 162 |

## GCC 15.2.0, LTO

| scenario | LuaEmbed | sol2 | sol2 safe | LuaBridge3 | LuaBridge3 strict | LuaBridge |
|---|---:|---:|---:|---:|---:|---:|
| table_global_string_get | 8 | 10 | 11 | 55 | 56 | 61 |
| table_global_string_set | 11 | 9 | 10 | 9 | 9 | 8 |
| table_get | 11 | 11 | 20 | 80 | 80 | 107 |
| table_set | 19 | 14 | 16 | 73 | 74 | 105 |
| table_chained_get | 33 | 24 | 27 | 85 | 90 | 296 |
| table_chained_set | 32 | 27 | 28 | 83 | 80 | 293 |
| c_function | 51 | 101 | 204 | 65 | 60 | 45 |
| c_function_through_lua_in_c | 37 | 21 | 44 | 64 | 64 | 71 |
| lua_function_in_c | 27 | 12 | 37 | 41 | 39 | 61 |
| member_function_call | 167 | 318 | 581 | 285 | 276 | 220 |
| userdata_variable_access | 268 | 236 | 549 | 394 | 376 | 364 |
| userdata_variable_access_large | 260 | 255 | 565 | 389 | 356 | – |
| userdata_variable_access_last | 262 | 257 | 558 | 382 | 351 | – |
| multi_return_lua | 61 | 106 | 211 | 70 | 69 | 42 |
| multi_return | 42 | 27 | 62 | 72 | 69 | – |
| stateful_function_object | 40 | 14 | 44 | 58 | 55 | – |
| derived_base | 338 | 544 | 1130 | 1072 | 1048 | – |
| return_userdata | 165 | 206 | 303 | 253 | 245 | 221 |
| optional_success | 25 | 35 | 38 | 24 | 25 | 217 |
| optional_half_failure | 20 | 28 | 27 | 18 | 18 | 203 |
| optional_failure | 12 | 12 | 12 | 11 | 11 | 21 |
| implicit_inheritance | 91 | 143 | 255 | 210 | 212 | – |
| userdata_variable_write | 97 | 122 | 290 | 137 | 133 | 130 |
| userdata_property_getter | 106 | 132 | 301 | 155 | 148 | 137 |
| userdata_property_setter | 97 | 127 | 292 | 154 | 145 | 136 |
| lambda_capture | 58 | 102 | 210 | 61 | 57 | 48 |
| shared_ptr_return | 140 | 266 | 480 | 319 | 308 | – |
| shared_ptr_pass | 113 | 111 | 209 | 94 | 94 | – |
| static_member_function_call | 64 | 210 | 332 | 143 | 143 | 91 |
| derived_method_call | 95 | 203 | 433 | 162 | 158 | 125 |

## Clang 21.1.8, LTO

| scenario | LuaEmbed | sol2 | sol2 safe | LuaBridge3 | LuaBridge3 strict | LuaBridge |
|---|---:|---:|---:|---:|---:|---:|
| table_global_string_get | 9 | 9 | 10 | 32 | 33 | 50 |
| table_global_string_set | 16 | 9 | 9 | 9 | 9 | 9 |
| table_get | 11 | 11 | 12 | 71 | 68 | 63 |
| table_set | 18 | 11 | 15 | 52 | 48 | 65 |
| table_chained_get | 22 | 26 | 25 | 78 | 75 | 180 |
| table_chained_set | 25 | 26 | 25 | 57 | 56 | 175 |
| c_function | 63 | 78 | 140 | 51 | 51 | 41 |
| c_function_through_lua_in_c | 42 | 16 | 32 | 41 | 39 | 41 |
| lua_function_in_c | 37 | 12 | 25 | 29 | 29 | 37 |
| member_function_call | 178 | 282 | 436 | 210 | 210 | 203 |
| userdata_variable_access | 265 | 222 | 384 | 288 | 291 | 329 |
| userdata_variable_access_large | 265 | 235 | 417 | 266 | 264 | – |
| userdata_variable_access_last | 263 | 236 | 413 | 264 | 267 | – |
| multi_return_lua | 65 | 85 | 141 | 64 | 62 | 42 |
| multi_return | 52 | 19 | 39 | 45 | 45 | – |
| stateful_function_object | 45 | 15 | 31 | 37 | 36 | – |
| derived_base | 362 | 455 | 918 | 774 | 772 | – |
| return_userdata | 182 | 175 | 246 | 201 | 198 | 203 |
| optional_success | 23 | 19 | 19 | 20 | 19 | 117 |
| optional_half_failure | 22 | 18 | 17 | 18 | 19 | 116 |
| optional_failure | 14 | 11 | 11 | 12 | 12 | 19 |
| implicit_inheritance | 107 | 106 | 169 | 157 | 159 | – |
| userdata_variable_write | 108 | 103 | 202 | 109 | 111 | 119 |
| userdata_property_getter | 113 | 108 | 209 | 109 | 109 | 130 |
| userdata_property_setter | 105 | 104 | 210 | 111 | 113 | 118 |
| lambda_capture | 67 | 74 | 144 | 51 | 49 | 41 |
| shared_ptr_return | 157 | 233 | 372 | 248 | 256 | – |
| shared_ptr_pass | 117 | 88 | 149 | 74 | 77 | – |
| static_member_function_call | 66 | 172 | 255 | 102 | 102 | 79 |
| derived_method_call | 112 | 177 | 326 | 110 | 110 | 115 |
