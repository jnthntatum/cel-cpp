/**
 * TypeScript interfaces matching the Protobuf JSON representation of
 * `cel-cpp/tools/playground/playground.proto`.
 */

export interface ContainerAlias {
  alias: string;
  qualifiedName: string;
}

export interface ContainerConfig {
  name?: string;
  abbreviations?: string[];
  aliases?: ContainerAlias[];
}

export interface ExtensionConfig {
  name: string;
  /** Non-negative integer string ("0", "1", ...), "latest", or omitted ("0"). */
  version?: string;
}

export interface FunctionSelector {
  name: string;
  overloadIds?: string[];
}

export interface StandardLibraryConfig {
  disabled?: boolean;
  disableMacros?: boolean;
  includeMacros?: string[];
  excludeMacros?: string[];
  includeFunctions?: FunctionSelector[];
  excludeFunctions?: FunctionSelector[];
}

export interface TypeInfo {
  typeName: string;
  params?: TypeInfo[];
  isTypeParam?: boolean;
}

export interface TypeDeclaration {
  name: string;
  kind?: 'opaque';
  params?: string[];
}

export interface VariableConfig {
  name: string;
  description?: string;
  type?: string;
  typeInfo?: TypeInfo;
  constantValue?: unknown;
}

export interface FunctionOverloadConfig {
  id?: string;
  examples?: string[];
  signature?: string;
  target?: string;
  args?: string[];
  returnType: string;
}

export interface FunctionConfig {
  name: string;
  description?: string;
  overloads: FunctionOverloadConfig[];
}

export interface EnvConfig {
  name?: string;
  description?: string;
  container?: ContainerConfig;
  extensions?: ExtensionConfig[];
  stdlib?: StandardLibraryConfig;
  contextVariable?: string;
  types?: TypeDeclaration[];
  variables?: VariableConfig[];
  functions?: FunctionConfig[];
}

export interface EvaluateRequest {
  expression: string;
  env?: EnvConfig;
  bindings?: Record<string, unknown>;
  compileOnly?: boolean;
  maxComprehensionIterations?: number;
}

export interface Issue {
  severity: string;
  line: number;
  column: number;
  message: string;
}

export interface EvaluateResponse {
  ok: boolean;
  stage: 'request' | 'config' | 'compile' | 'bind' | 'eval' | 'ok' | string;
  error: string;
  issues: Issue[];
  checkedType: string;
  astText: string;
  resultType: string;
  resultDebug: string;
  resultJson?: unknown;
}

export interface ExtensionMetadata {
  name: string;
  alias: string;
  latestVersion: number;
  description: string;
}

export interface MetadataResponse {
  extensions: ExtensionMetadata[];
}
