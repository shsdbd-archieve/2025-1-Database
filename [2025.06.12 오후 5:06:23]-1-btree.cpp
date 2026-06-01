#include "btree.hpp"
#include <iostream> 
#include <cstring>
#include <vector>
#include <atomic>
btree::btree(){
	root = new page(LEAF);
	height = 1;
};

void btree::insert(char *key, uint64_t val){
    std::vector<page*> parent_stack;  // internal 노드들을 저장할 스택
	uint64_t tgt_version = 0; 

	//일단 insert하기 전에 b트리가 생성되어있고, 단 하나 있는 page가 root상태.
	//그러면 btree 루트 노드부터 lookup을 하는데 여기서도 leaf랑 internal을 구분
	page* tgt_node = root;
	while(!tgt_node->try_read_lock(tgt_version = tgt_node->read_version()))	; // 읽기 잠금
	//페이지 내 레코드 순회
	while (tgt_node->get_type() != LEAF) {
        parent_stack.push_back(tgt_node);  // internal 노드 저장
		slot_header* hdr = (slot_header*)tgt_node;  // 현재 노드의 헤더
        uint32_t num_keys = hdr->get_num_data();  // 내부 노드의 key 개수
		void *offset_array = hdr->get_offset_array();  // offset array의 시작 주소
        int i;
        for (i = 0; i < num_keys; i++) {
			uint16_t offset = *(uint16_t *)((uint64_t)offset_array + i * sizeof(uint16_t));
			void* rec = (void*)((uint64_t)tgt_node + offset);//get2byte가 page.cpp에 정의되어있어서 직접 2byte를 읽어오는 방식으로 변경
            char* k = tgt_node->get_key(rec);  // i번째 key
            if (strcmp(key, k) < 0) break; // 찾고자 하는 key보다 큰 key를 만나면 반복문 종료
        }

        // i번째보다 작으면 i번째 pointer의 왼쪽 자식으로.
        // → i == 0이면 leftmost pointer 사용
		page *child = nullptr;
		uint64_t child_version= 0;
        if (i == 0) {
			child = tgt_node->get_leftmost_ptr(); // leftmost pointer를 가져옴
        } else { //i-1번째 key의 value(주소)를 target node로 설정
			uint16_t offset = *(uint16_t *)((uint64_t)offset_array + (i-1)* sizeof(uint16_t));
            void* rec = (void*)((uint64_t)tgt_node + offset);
			char* k = tgt_node->get_key(rec);
    		uint64_t ptr_val = tgt_node->get_val(k);
    		child = (page*)ptr_val;
        }
		while(!child->try_read_lock(child_version = child->read_version()))	; // 새로운 tgt node 읽기 잠금
		tgt_node->read_unlock(tgt_version); // 직전 tgt노드 Rlock 해제
		tgt_node = child;
		tgt_version = child_version;
    }
	//leaf 도착. Wlock 취득
	while(!tgt_node->try_write_lock())	;
	//split일어나면 다시 그 부모부터 Wlock을 걸어야함.

	page *new_node = nullptr;
	while(tgt_node->insert(key, val) == false) {//insert 수행, 실패시 split 

		char *parent_key = nullptr;
		if (tgt_node == root) {
			//루트 노드가 split되면 새로운 루트 노드를 생성
			page *new_root = new page(INTERNAL);
			while(!new_root->try_write_lock())	; // 새로운 루트 노드에 Wlock을 걸어줌.
			new_node = tgt_node->split(key, val, &parent_key);
			//split 시 defrag에 의해 tgt_node의 version 필드가 초기화됨. 다시 tgt Wlock;
			while(!tgt_node->try_write_lock());
			
			new_root->set_leftmost_ptr(tgt_node);
			new_root->insert(parent_key, (uint64_t)new_node);//새로운 root에 split으로 생성된 노드의 최소 키와 페이지 주소를 넣어줌.
			root = new_root;
			height++;
			root->write_unlock(); // 새로운 루트 노드의 Wlock 해제
			break; //루트가 split되면 더 이상 반복할 필요 없음
		} 
		else { //split할 tgt_node가 root가 아닌 경우
			tgt_node->write_unlock(); // 현재 leaf 노드의 Wlock 해제: 데드락 방지. 부모부터 다시 내려가야함.
			page* parent = parent_stack.back(); // 부모 노드 가져오기
			parent_stack.pop_back();
			while (!parent->try_write_lock()) ; //부모-tgt 순으로 Wlock 취득
			while(!tgt_node->try_write_lock())	; 

			new_node = tgt_node->split(key, val, &parent_key);
			//split 시 defrag에 의해 tgt_node의 version 필드가 초기화됨. 다시 tgt Wlock;
			while(!tgt_node->try_write_lock());
			key = parent_key; // 부모 페이지에 추가할 (split으로 생성된 노드의 최소) key 와 노드의 주소
			val = (uint64_t)new_node; 
			tgt_node->write_unlock();
			tgt_node = parent;
		}
	}
	tgt_node->write_unlock(); 

}

uint64_t btree::lookup(char *key){
	uint64_t tgt_version = 0; 
	//insert 함수 재사용
	page* tgt_node = root;
	// root Rlock 취득
	while(!tgt_node->try_read_lock(tgt_version = tgt_node->read_version())); // 읽기 잠금
	while (tgt_node->get_type() != LEAF) {
		slot_header* hdr = (slot_header*)tgt_node;  
		void *offset_array = hdr->get_offset_array(); 
		uint32_t num_keys = hdr->get_num_data(); 
		int i;
		for (i = 0; i < num_keys; i++) {
			uint16_t offset = *(uint16_t *)((uint64_t)offset_array + i * sizeof(uint16_t));
			void* rec = (void*)((char*)tgt_node + offset);
			char* k = tgt_node->get_key(rec);  
			if (strcmp(key, k) < 0) break;
		}
		page* temp_node = tgt_node;//타겟노드를 잠깐 저장. 타겟노드 바꾸고 Rlock해제하기 위함
		uint64_t temp_version = tgt_version;// 직전 노드의 버전 저장. 해제할 때 필요
		if (i == 0) {
			// i가 0이면 leftmost pointer를 사용
			tgt_node = tgt_node->get_leftmost_ptr();// Rlock이 있는 상태에서 leftmost pointer를 가져옴, 
			while(!tgt_node->try_read_lock(tgt_version = tgt_node->read_version())); // 새로운 tgt node 읽기 잠금 
			temp_node->read_unlock(temp_version); // 직전 tgt노드 읽기 잠금 해제
		} else {
			uint16_t offset = *(uint16_t *)((uint64_t)offset_array + (i-1)* sizeof(uint16_t));
            void* rec = (void*)((uint64_t)tgt_node + offset);
			char* k = tgt_node->get_key(rec);
			uint64_t ptr_val = tgt_node->get_val(k);
			tgt_node = (page*)ptr_val;
			while(!tgt_node->try_read_lock(tgt_version = tgt_node->read_version())); // 새로운 tgt node 읽기 잠금
			temp_node->read_unlock(temp_version); // 직전노드 읽기 잠금 해제
		}
	}
	//insert에서 추가할 위치를 찾는 것과 동일하게 key가 "있을법한" page를 찾았으니 이 page에서 key를 찾음
	uint64_t val = 0;
	val = tgt_node->find(key);
	if (!tgt_node->validate_read(tgt_version)) {
    tgt_node->read_unlock(tgt_version);
    return lookup(key); // 재시도
	}
	tgt_node->read_unlock(tgt_version); // 리프노드 읽기 잠금 해제
	return val;
}
