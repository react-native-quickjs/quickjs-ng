globalThis.rejectedLater ??= Promise.withResolvers();
await globalThis.rejectedLater.promise;
