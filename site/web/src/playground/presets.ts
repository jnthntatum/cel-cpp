import type { EnvConfig } from './types';

export interface PlaygroundPreset {
  id: string;
  label: string;
  expression: string;
  env: EnvConfig;
  bindings: Record<string, unknown>;
  compileOnly?: boolean;
}

export const PLAYGROUND_PRESETS: PlaygroundPreset[] = [
  {
    id: 'basics',
    label: 'Basics & Typed Variables',
    expression: `user.name + ' is ' + (age >= 21 ? 'an adult' : 'a minor') +
' with ' + string(roles.size()) + ' roles (admin=' + string('admin' in roles) + ')'`,
    env: {
      name: 'basics',
      variables: [
        { name: 'user', type: 'map<string, dyn>' },
        { name: 'age', type: 'int' },
        { name: 'roles', type: 'list<string>' },
      ],
    },
    bindings: {
      user: { name: 'Alice', department: 'Platform' },
      age: 30,
      roles: ['admin', 'reviewer'],
    },
  },
  {
    id: 'extensions',
    label: 'Standard Extensions (strings, math, lists, optional, network)',
    expression: `cel.bind(nums, [3, 1, 4, 1, 5, 9].distinct().sort(),
  'max=%d, sorted=%s, inNet=%s, opt=%d'.format([
    math.greatest(nums[0], nums[nums.size() - 1]),
    nums.map(n, string(n)).join(','),
    string(cidr('10.0.0.0/8').containsIP(ip(client_ip))),
    maybe_limit.orValue(100)
  ])
)`,
    env: {
      name: 'extensions-demo',
      extensions: [
        { name: 'bindings', version: 'latest' },
        { name: 'strings', version: 'latest' },
        { name: 'math', version: 'latest' },
        { name: 'lists', version: 'latest' },
        { name: 'optional', version: 'latest' },
        { name: 'network', version: 'latest' },
      ],
      variables: [
        { name: 'client_ip', type: 'string' },
        { name: 'maybe_limit', type: 'optional_type<int>' },
      ],
    },
    bindings: {
      client_ip: '10.42.0.7',
      maybe_limit: null,
    },
  },
  {
    id: 'container',
    label: 'Container, Abbreviations & Timestamps',
    expression: `created_at > timestamp('2025-01-01T00:00:00Z') &&
created_at + ttl > timestamp('2026-01-01T00:00:00Z')`,
    env: {
      name: 'container-demo',
      container: {
        name: 'google.protobuf',
        abbreviations: ['google.protobuf.Timestamp'],
        aliases: [{ alias: 'dur', qualifiedName: 'google.protobuf.Duration' }],
      },
      variables: [
        { name: 'created_at', type: 'google.protobuf.Timestamp' },
        { name: 'ttl', type: 'google.protobuf.Duration' },
      ],
    },
    bindings: {
      created_at: '2026-06-15T12:00:00Z',
      ttl: '1h30m',
    },
  },
  {
    id: 'stdlib',
    label: 'Constants & Stdlib Subsetting',
    expression: `request_count <= max_requests && !banned_users.exists(u, u == caller)`,
    env: {
      name: 'restricted-stdlib',
      stdlib: {
        excludeMacros: ['exists_one'],
        excludeFunctions: [{ name: 'matches' }],
      },
      variables: [
        { name: 'max_requests', type: 'int', constantValue: 100 },
        { name: 'request_count', type: 'int' },
        { name: 'caller', type: 'string' },
        { name: 'banned_users', type: 'list<string>' },
      ],
    },
    bindings: {
      request_count: 42,
      caller: 'alice',
      banned_users: ['mallory', 'eve'],
    },
  },
  {
    id: 'custom-types',
    label: 'Custom Types & Functions (Compile-Only)',
    expression: `user.greet(42) == 'hello' && type(payload) == com.example.Box`,
    compileOnly: true,
    env: {
      name: 'custom-declarations',
      types: [{ name: 'com.example.Box', kind: 'opaque', params: ['~T'] }],
      variables: [
        { name: 'user', type: 'string' },
        { name: 'payload', type: 'com.example.Box<int>' },
      ],
      functions: [
        {
          name: 'greet',
          description: 'Custom member function declared for type-checking',
          overloads: [
            {
              signature: 'string.greet(int)',
              returnType: 'string',
            },
          ],
        },
      ],
    },
    bindings: {},
  },
];
