// Licensed to the Apache Software Foundation (ASF) under one
// or more contributor license agreements.  See the NOTICE file
// distributed with this work for additional information
// regarding copyright ownership.  The ASF licenses this file
// to you under the Apache License, Version 2.0 (the
// "License"); you may not use this file except in compliance
// with the License.  You may obtain a copy of the License at
//
//   http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing,
// software distributed under the License is distributed on an
// "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY
// KIND, either express or implied.  See the License for the
// specific language governing permissions and limitations
// under the License.

#include <cctype>

#include "common/status.h"
#include "core/column/column_string.h"
#include "core/data_type/data_type_number.h"
#include "exprs/function/function.h"
#include "exprs/function/simple_function_factory.h"

namespace doris {

class FunctionHammingDistance : public IFunction {
public:
    static constexpr auto name = "hamming_distance";

    static FunctionPtr create() { return std::make_shared<FunctionHammingDistance>(); }

    String get_name() const override { return name; }

    size_t get_number_of_arguments() const override { return 2; }

    DataTypePtr get_return_type_impl(const DataTypes& arguments) const override {
        return std::make_shared<DataTypeInt64>();
    }

    Status execute_impl(FunctionContext* context, Block& block, const ColumnNumbers& arguments,
                        uint32_t result, size_t input_rows_count) const override {
        const auto* col_left =
                assert_cast<const ColumnString*>(block.get_by_position(arguments[0]).column.get());
        const auto* col_right =
                assert_cast<const ColumnString*>(block.get_by_position(arguments[1]).column.get());

        auto res_column = ColumnInt64::create();
        auto& res_data = res_column->get_data();
        res_data.resize(input_rows_count);

        for (size_t i = 0; i < input_rows_count; ++i) {
            StringRef left = col_left->get_data_at(i);
            StringRef right = col_right->get_data_at(i);

            int64_t distance = 0;
            size_t li = 0;
            size_t ri = 0;

            while (li < left.size && ri < right.size) {
                int left_len = _get_code_point_byte_len(left.data, li, left.size);
                int right_len = _get_code_point_byte_len(right.data, ri, right.size);

                if (left_len <= 0 || right_len <= 0) {
                    // Invalid UTF-8: if same skip length, treat as equal
                    if (left_len != right_len) {
                        distance++;
                    }
                    li += -left_len;
                    ri += -right_len;
                    continue;
                }

                // Compare code points
                if (left_len != right_len ||
                    _compare_code_points(left.data, li, left_len, right.data, ri, right_len) != 0) {
                    distance++;
                }

                li += left_len;
                ri += right_len;
            }

            // Both strings must be fully consumed (same number of code points)
            if (li != left.size || ri != right.size) {
                return Status::InvalidArgument(
                        "The input strings to hamming_distance function must have the same "
                        "length");
            }

            res_data[i] = distance;
        }

        block.replace_by_position(result, std::move(res_column));
        return Status::OK();
    }

private:
    /**
     * Get the byte length of the UTF-8 code point at position pos.
     * Returns:
     *   > 0: valid byte length (1-4)
     *   < 0: invalid UTF-8, absolute value = bytes to skip
     */
    static int _get_code_point_byte_len(const char* data, size_t pos, size_t len) {
        if (pos >= len) return 0;

        unsigned char c = static_cast<unsigned char>(data[pos]);

        // ASCII (1 byte)
        if (c < 0x80) return 1;

        // Determine expected sequence length
        int seq_len;
        if ((c & 0xE0) == 0xC0) {
            seq_len = 2;
        } else if ((c & 0xF0) == 0xE0) {
            seq_len = 3;
        } else if ((c & 0xF8) == 0xF0) {
            seq_len = 4;
        } else {
            // Invalid leading byte, skip 1
            return -1;
        }

        // Not enough bytes remaining
        if (pos + seq_len > len) return -1;

        // Validate continuation bytes
        for (int i = 1; i < seq_len; i++) {
            if ((static_cast<unsigned char>(data[pos + i]) & 0xC0) != 0x80) {
                return -1;
            }
        }

        // Decode and validate code point value
        int cp = 0;
        switch (seq_len) {
        case 2:
            cp = ((c & 0x1F) << 6) | (data[pos + 1] & 0x3F);
            break;
        case 3:
            cp = ((c & 0x0F) << 12) | ((data[pos + 1] & 0x3F) << 6) | (data[pos + 2] & 0x3F);
            break;
        case 4:
            cp = ((c & 0x07) << 18) | ((data[pos + 1] & 0x3F) << 12) |
                 ((data[pos + 2] & 0x3F) << 6) | (data[pos + 3] & 0x3F);
            break;
        }

        // Overlong encoding check
        if (seq_len == 2 && cp < 0x80) return -2;
        if (seq_len == 3 && cp < 0x800) return -3;
        if (seq_len == 4 && cp < 0x10000) return -4;

        // Surrogate range check
        if (cp >= 0xD800 && cp <= 0xDFFF) return -seq_len;

        return seq_len;
    }

    /**
     * Compare two UTF-8 code points byte-by-byte.
     * Returns 0 if equal, non-zero otherwise.
     * Both code points are assumed to be valid (caller checked byte_len > 0).
     */
    static int _compare_code_points(const char* left, size_t li, int left_len,
                                    const char* right, size_t ri, int right_len) {
        if (left_len != right_len) return 1;
        return memcmp(left + li, right + ri, left_len);
    }
};

void register_function_hamming_distance(SimpleFunctionFactory& factory) {
    factory.register_function<FunctionHammingDistance>();
}

} // namespace doris
