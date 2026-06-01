#include "page.hpp"
#include <iostream> 
#include <cstring> 
#include <vector>
#include <algorithm> // std::sort
#include <cstdlib> // for strdup and free
#include <atomic>

uint64_t page::read_version(){
    return version.load();;
}
bool page::validate_read(uint64_t old_version){
    return old_version == read_version(); // 읽기 버전이 현재 버전과 일치하는지 확인
}
bool page::try_read_lock(uint64_t version){
    if (version % 2 == 0) { // version이 짝수면 허용
        // 읽기 잠금 성공
        return true;
    } else {
        // 읽기 잠금 실패
        return false;
    }
}
bool page::try_write_lock() {
    uint64_t current_version = version.load();
    if (current_version % 2 != 0) return false; // 홀수 → 이미 lock 중
    return version.compare_exchange_strong(current_version, current_version + 1);
}

bool page::read_unlock(uint64_t old_version){
    if (validate_read(old_version)) {
        // 읽기 잠금 해제 성공
        return true;
    } else {
        // 읽기 잠금 해제 실패
        return false;
    }
}
void page::write_unlock() {
    int expected = version.load(std::memory_order_relaxed);
    if ((expected & 1) == 0) {
        // 이미 unlock 상태인데 unlock 시도 → 잘못된 사용
        throw std::runtime_error("Attempt to unlock a page that is not locked");
    }
    version.fetch_add(1, std::memory_order_release);
}

void put2byte(void *dest, uint16_t data){
	*(uint16_t*)dest = data;
}

uint16_t get2byte(void *dest){
	return *(uint16_t*)dest;
}

page::page(uint16_t type) : version(0) {
	hdr.set_num_data(0);
	hdr.set_data_region_off(PAGE_SIZE-1-sizeof(page*));
	hdr.set_offset_array((void*)((uint64_t)this+sizeof(slot_header)));
	hdr.set_page_type(type);
}

uint16_t page::get_type(){
	return hdr.get_page_type();
}

//레코드 주소값을 활용해 레코드의 크기/키/밸류값을 구함
uint16_t page::get_record_size(void *record){
	uint16_t size = *(uint16_t *)record;
	return size;
}

char *page::get_key(void *record){
	char *key = (char *)((uint64_t)record+sizeof(uint16_t));
	return key;
}

uint64_t page::get_val(void *key){
	uint64_t val= *(uint64_t*)((uint64_t)key+(uint64_t)strlen((char*)key)+1);
	return val;
}

void page::set_leftmost_ptr(page *p){
	leftmost_ptr = p;
}

page *page::get_leftmost_ptr(){
	return leftmost_ptr;	
}
// btree.cpp에서 이 함수를 그대로 사용하면서 b+tree에서도 작동할 수 있게 만듦.
//주어진 slotted page안에서 key를 찾음. 키가 있으면 밸류 리턴. 없음0리턴
uint64_t page::find(char *key){
	uint32_t num_data = hdr.get_num_data();//현재 record 수
    void *offset_array = hdr.get_offset_array();//offset array의 시작 주소

	// offset array를 통해 각 record의 위치를 찾고, key를 비교하여 일치하면 value를 리턴
    for (uint32_t i = 0; i < num_data; i++) {
        uint16_t off = get2byte((uint16_t *)((uint64_t)offset_array + i * sizeof(uint16_t)));
        void *record_ptr = (void *)((uint64_t)this + off);
        char *stored_key = get_key(record_ptr);
        int strcmp_result = strcmp(key, stored_key);
		if(strcmp_result == 0) return get_val(stored_key);
	}

    return 0; // find실패시
}

//key와 value, 이들(레코드)의 크기를 page에 저장. 
//offset array도 이들 정보를 포함,정렬돼있어야함
//저장성공 true 실패시 false 리턴
bool page::insert(char *key,uint64_t val){
	uint16_t key_len = strlen(key) + 1;// null terminator 포함한 key의 길이
    uint16_t record_size = sizeof(uint16_t) + key_len + sizeof(uint64_t); // 2바이트 + key + value

    if (is_full(record_size)) return false;//추가하려는 record가 들어갈 자리가 있는지 체크

    uint32_t num_data = hdr.get_num_data();//현재 record 수
    void *offset_array = hdr.get_offset_array();//offset array의 시작 주소

    // 새로운 record 위치: 현재 data_region_off에서 추가할 record_size만큼 뺌. page 내 이 위치의 실제 메모리 주소를 계산 
    uint16_t new_record_offset = hdr.get_data_region_off() - record_size;
    void *record_ptr = (void *)((uint64_t)this + new_record_offset);

    // Record 구성: [2바이트 size][문자열 key][8바이트 val]
    put2byte(record_ptr, record_size);
    memcpy((void *)((uint64_t)record_ptr + sizeof(uint16_t)), key, key_len);//key를 rec_ptr+2byte위치에 복사
    memcpy((void *)((uint64_t)record_ptr + sizeof(uint16_t) + key_len), &val, sizeof(uint64_t));//value를 rec_ptr+2byte+key_len위치에 복사

    // offset배열에서 새 record의 주소를 삽입할 위치 찾기. 새로운 key와 기존 key를 비교하여 정렬된 위치를 찾음
    int insert_pos = 0;
    for (; insert_pos < num_data; insert_pos++) {
        uint16_t off = get2byte((uint16_t *)((uint64_t)offset_array + insert_pos * sizeof(uint16_t)));
        void *existing_record = (void *)((uint64_t)this + off);
        char *existing_key = get_key(existing_record);
        if (strcmp(key, existing_key) < 0) break;
    }

    // 새 Offset이 들어갈 곳 뒤의 array 뒤로 밀기
    for (int i = num_data; i > insert_pos; i--) {
        uint16_t *dest = (uint16_t *)((uint64_t)offset_array + i * sizeof(uint16_t));
        uint16_t *src = (uint16_t *)((uint64_t)offset_array + (i - 1) * sizeof(uint16_t));
        *dest = *src;
    }

    // 새로운 offset 삽입
    put2byte((uint16_t *)((uint64_t)offset_array + insert_pos * sizeof(uint16_t)), new_record_offset);

    // 데이터 수, 데이터 오프셋 갱신
    hdr.set_num_data(num_data + 1);
    hdr.set_data_region_off(new_record_offset);

    return true;
}

page* page::split(char* key, uint64_t val, char** parent_key) {
	// split을 유발한 레코드를 포함해 정렬하기 위한 임시 구조체
    struct temp_record {
        char* key;
        uint64_t val;
    };
    page* new_page = new page(this->get_type());// 새로운 페이지 생성
    slot_header* hdr = (slot_header*)this; // 원래(이하 OG) 페이지의 헤더
    uint16_t* offset_arr = (uint16_t*)hdr->get_offset_array();//OG페이지 내 offset arr의 주소
    uint32_t rec_num = hdr->get_num_data(); // OG 페이지의 현재(:split 이전, split유발 rec도 추가안된 채) 레코드 수

    // (1) 기존 레코드 + 삽입 레코드 정렬
    std::vector<temp_record> records;//split을 유발한 레코드를 포함해 정렬하기 위한 임시 벡터
    for (uint32_t i = 0; i < rec_num; i++) {
        uint16_t offset = *(uint16_t*)((uint64_t)offset_arr + i * sizeof(uint16_t));//get2byte한거임 : offset arr에서 i번째 레코드의 offset을 가져옴
        void* rec = (void*)((char*)this + offset);// page주소 + i번째 rec의 offset =>i 번째 rec을 가리킴
        char* k = get_key(rec);
        uint64_t v = get_val(k);
        records.push_back({strdup(k), v});// OG 페이지의 모든 레코드들을 임시 벡터에 저장
    }
    records.push_back({strdup(key), val});// split 유발한 레코드도.

    // (2) key 기준 정렬
    std::sort(records.begin(), records.end(), [](const temp_record& a, const temp_record& b) {
        return strcmp(a.key, b.key) < 0;
    });

    // (3) split 기준 결정 (upper bound)
    uint32_t total = records.size();//// OG 페이지의 레코드 수 + 새 레코드
    uint32_t split_idx = (total + 1) / 2;  // ⌈n/2⌉

    // (4) this 노드 초기화
    hdr->set_num_data(0);  // insert()에서 자동 증가할거라 0으로.
    //OG 페이지에 split_idx 앞의 레코드들 삽입
    hdr->set_data_region_off(PAGE_SIZE - 1 - sizeof(page*)); // data region의 오프셋 초기화
    for (uint32_t i = 0; i < split_idx; i++) {
        this->insert(records[i].key, records[i].val);
    }

    // (5) new_page로 나머지 복사
    for (uint32_t i = split_idx; i < total; i++) {
        new_page->insert(records[i].key, records[i].val);
    }

    // (6) 부모에 올라갈 key는 new_page의 첫 번째 key
    slot_header* new_hdr = (slot_header*)new_page;
    uint16_t* new_offset_arr = (uint16_t*)new_hdr->get_offset_array();
    uint16_t first_offset = get2byte((uint16_t*)(uint64_t)new_offset_arr);
    void* first_rec = (char*)new_page + first_offset;
    *parent_key = strdup(new_page->get_key(first_rec));

    // (7) 정리
    this->defrag();
	// (8) strdup된 key 해제
	for (auto& rec : records) {
    	free(rec.key);
	}
    return new_page;
}

bool page::is_full(uint64_t inserted_record_size){
	uint16_t data_off = hdr.get_data_region_off();// 현재 data region의 offset
    uint32_t num_data = hdr.get_num_data();// 현재 record 수
    uint16_t offset_array_size = (num_data + 1) * sizeof(uint16_t); // 추가될 offset 하나를 포함한 배열의 총 크기
    uint64_t required_space = inserted_record_size + offset_array_size;// 필요한 공간 = 추가될 record 크기 + offset array의 총 크기

    uint64_t available_space = data_off - ((uint64_t)hdr.get_offset_array() - (uint64_t)this);//가용공간 = offset배열의 주소 - page의 시작주소(실제 메모리 주소) => slot hdr와 추가 전 data region을 뺀 공간

    return required_space > available_space;//추가할 수 있으면 true, 없으면 false
	
}

void page::defrag(){
	page *new_page = new page(get_type());
	int num_data = hdr.get_num_data();
	void *offset_array=hdr.get_offset_array();
	void *stored_key=nullptr;
	uint16_t off=0;
	uint64_t stored_val=0;
	void *data_region=nullptr;

	for(int i=0; i<num_data; i++){
		off= *(uint16_t *)((uint64_t)offset_array+i*2);	
		data_region = (void *)((uint64_t)this+(uint64_t)off);
		stored_key = get_key(data_region);
		stored_val= get_val((void *)stored_key);
		new_page->insert((char*)stored_key,stored_val);
	}	
	new_page->set_leftmost_ptr(get_leftmost_ptr());

	memcpy(this, new_page, sizeof(page));
	hdr.set_offset_array((void*)((uint64_t)this+sizeof(slot_header)));
	delete new_page;
	

}

void page::print(){
	uint32_t num_data = hdr.get_num_data();
	uint16_t off=0;
	uint16_t record_size= 0;
	void *offset_array=hdr.get_offset_array();
	void *stored_key=nullptr;
	uint64_t stored_val=0;

	printf("## slot header\n");
	printf("Number of data :%d\n",num_data);
	printf("offset_array : |");
	for(int i=0; i<num_data; i++){
		off= *(uint16_t *)((uint64_t)offset_array+i*2);	
		printf(" %d |",off);
	}
	printf("\n");

	void *data_region=nullptr;
	for(int i=0; i<num_data; i++){
		off= *(uint16_t *)((uint64_t)offset_array+i*2);	
		data_region = (void *)((uint64_t)this+(uint64_t)off);
		record_size = get_record_size(data_region);
		stored_key = get_key(data_region);
		stored_val= get_val((void *)stored_key);
		printf("==========================================================\n");
		printf("| data_sz:%u | key: %s | val :%lu | key_len:%lu\n",record_size,(char*)stored_key, stored_val,strlen((char*)stored_key));

	}
}




