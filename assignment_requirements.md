# B-Tree / Slotted-Page 과제 요구서

## 개요
학생은 Slotted-page 기반의 B-tree(B+tree 호환 가능) 자료구조와 낙관적 버전 기반 페이지 잠금 메커니즘을 구현한다. 핵심은 페이지 내부의 레코드 삽입/검색/분할(split)/재정렬(defrag)과 노드 수준의 동시성 제어이다.

## 학습 목표
- Slotted page 레이아웃 이해 및 구현
- B-tree/B+tree의 노드 분할과 부모 업데이트 로직 구현
- 낙관적 동시성 제어(버전 기반 읽기/쓰기 잠금) 설계 및 적용
- 메모리 레이아웃(오프셋 배열, 레코드 포맷)과 문자열 키 정렬 처리

## 요구 기능
- 페이지 구조
  - 페이지 크기는 매크로 `PAGE_SIZE`로 정의.
  - 페이지는 `slot_header`와 offset array, data region, `leftmost_ptr`, `version` 필드를 포함.
  - 레코드 형식: [2바이트 size][문자열 key(널 포함)][8바이트 value(uint64_t)]
- page 클래스 API (필수 메서드)
  - `uint64_t read_version()`
  - `bool try_read_lock(uint64_t version)` — 낙관적 읽기 허가 판정 (짝수/홀수 규칙)
  - `bool try_write_lock()` / `void write_unlock()` — 쓰기 잠금/해제
  - `bool validate_read(uint64_t old_version)` — 읽기 일관성 검증
  - `uint64_t find(char *key)` — 페이지 내 키 검색 (없으면 0 반환)
  - `bool insert(char *key, uint64_t val)` — 삽입, 공간 부족 시 false 반환
  - `page* split(char *key, uint64_t val, char** parent_key)` — 분할 수행, 부모에 올릴 키 반환
  - `void defrag()` — 페이지 재정렬/압축
  - `void set_leftmost_ptr(page*)`, `page* get_leftmost_ptr()`
- btree 클래스/모듈
  - `void insert(char *key, uint64_t val)` — 트리 탐색(부모 스택), 페이지 잠금(읽기→리프에서 쓰기), split 처리(루트 분할 포함), 부모 노드에 올리는 키 삽입
  - `uint64_t lookup(char *key)` — 루트부터 읽기 잠금으로 탐색, 노드 변경 시 재시도 가능
  - 부모 스택을 활용하여 non-root split 시 부모에 안전하게 업데이트
- 동작 규약
  - 읽기 잠금은 버전 기반(짝수 허용), 쓰기 잠금은 버전을 홀수로 만들어 획득하는 방식.
  - insert에서 공간 부족 시 `split` 호출하여 새 페이지 생성하고 부모에 최소 키를 삽입.
  - split 후 원본 페이지는 `defrag()`로 정리.

## 성능/제약
- 페이지 크기 및 오프셋 계산은 16비트 오프셋 사용을 가정.
- 키 비교는 `strcmp`(문자열) 사용.
- 단일 프로세스 멀티스레드 환경을 가정하되, 교착 상태를 최소화하도록 부모→자식 잠금 순서 준수.

## 인터페이스/파일 구조 (예시)
- 주요 파일: `page.hpp`, `page.cpp`, `btree.cpp`, `slot_header.hpp`
- 테스트용 간단 드라이버를 제공하여 삽입/검색/분할 시나리오 실행

## 제출물
- 완성된 소스 파일(컴파일 가능한 상태)
  - `page.hpp` / `page.cpp` (Slotted page 구현)
  - `btree.cpp` (트리 탐색 및 삽입/조회 로직)
  - `slot_header.hpp` (헤더 구조 정의)
  - 테스트 드라이버(예: `main.cpp`) 및 간단 빌드 스크립트(`Makefile` 또는 빌드 명령)

---
\