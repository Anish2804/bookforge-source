import { useSyncExternalStore } from 'react';

/** State shared between screens and changed from outside React, for example by the worker. */
export class Store<T extends object> {
  #value: T;
  #listeners = new Set<() => void>();
  constructor(initial: T) {
    this.#value = initial;
  }
  get = (): T => this.#value;
  set = (patch: Partial<T>): void => {
    this.#value = { ...this.#value, ...patch };
    for (const f of this.#listeners) f();
  };
  subscribe = (f: () => void): (() => void) => {
    this.#listeners.add(f);
    return () => this.#listeners.delete(f);
  };
}

/** `select` must return a stored value, not a new object. */
export function useStore<T extends object, S>(store: Store<T>, select: (value: T) => S): S {
  return useSyncExternalStore(store.subscribe, () => select(store.get()));
}
