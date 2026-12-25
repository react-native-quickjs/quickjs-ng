;(function(Array, TypeError, Symbol·asyncIterator, Object·defineProperty, Symbol·iterator, call, isConstructor) {
    "use strict" // result.length=i should throw if .length is not writable
    return async function fromAsync(arrayLike, mapFn=undefined, thisArg=undefined) {
        if (mapFn !== undefined && typeof mapFn !== "function") throw new TypeError("not a function")
        let result, i = 0, construct = isConstructor(this)
        let sync = false, method = arrayLike[Symbol·asyncIterator]
        if (method == null) sync = true, method = arrayLike[Symbol·iterator]
        if (method == null) {
            let {length} = arrayLike
            length = +length
            length = length > 0 ? length > 0x1fffffffffffff ? 0x1fffffffffffff : length - length % 1 : 0
            result = construct ? new this(length) : Array(length)
            while (i < length) {
                let value = await arrayLike[i]
                if (mapFn) value = await call(thisArg, mapFn, value, i)
                Object·defineProperty(result, i++, {__proto__: null, value, configurable: true, writable: true, enumerable: true})
            }
        } else {
            // the methods of the argument are read once, here; the loop waits for the values and closes the iterator
            const iter = call(arrayLike, method)
            const again = () => iter
            const items = sync ? {__proto__: null, [Symbol·iterator]: again} : {__proto__: null, [Symbol·asyncIterator]: again}
            result = construct ? new this() : Array()
            for await (let value of items) {
                if (mapFn) value = await call(thisArg, mapFn, value, i)
                Object·defineProperty(result, i++, {__proto__: null, value, configurable: true, writable: true, enumerable: true})
            }
        }
        result.length = i
        return result
    }
})
