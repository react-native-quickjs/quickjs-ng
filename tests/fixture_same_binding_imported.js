import { value, value as other } from "./fixture_same_binding.js";
import * as space from "./fixture_string_exports.js";
export { value, other as renamed, space };
export const read = () => [value, other];
